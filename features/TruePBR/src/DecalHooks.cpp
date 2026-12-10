#include "DecalHooks.h"

#include "MaterialRegistry.h"
#include "MaterialTags.h"
#include "RecordTextures.h"
#include "Render/HookRegistry.h"
#include "ShaderDataSwap.h"
#include "TextureSetHooks.h"

#include "RE/B/BSGeometry.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSShaderTextureSet.h"
#include "RE/B/BSTempEffectGeometryDecal.h"
#include "RE/B/BSTriShape.h"
#include "RE/D/DECAL_CREATION_DATA.h"
#include "RE/N/NiAlphaProperty.h"

#include <mutex>
#include <unordered_map>

namespace cs::features::true_pbr
{
	namespace
	{
		using Flag = RE::BSShaderProperty::EShaderPropertyFlag;

		// The ctor runs on job threads; projection runs later from the queue.
		class PendingDecals
		{
		public:
			void Set(const RE::BSTempEffectGeometryDecal* a_decal, const MaterialRecord* a_record)
			{
				const std::scoped_lock lock(_lock);
				if (a_record)
					_records[a_decal] = a_record;
				else
					_records.erase(a_decal);
			}

			const MaterialRecord* Take(const RE::BSTempEffectGeometryDecal* a_decal)
			{
				const std::scoped_lock lock(_lock);
				const auto node = _records.extract(a_decal);
				return node ? node.mapped() : nullptr;
			}

		private:
			std::mutex _lock;
			std::unordered_map<const RE::BSTempEffectGeometryDecal*, const MaterialRecord*> _records;
		};

		PendingDecals& Pending()
		{
			static PendingDecals pending;
			return pending;
		}

		// Upstream's skinned decal swap; the default class has no glow map.
		void ShadeAsPbr(RE::BSGeometry& a_geometry, const MaterialRecord& a_record)
		{
			// Loaded before Assign so no tag or registry lock is held across it.
			auto textures = RequestRecordTextures(a_record);
			auto* property = RE::BSLightingShaderProperty::Create();
			// A unique copy of the shared default, so the tag and fade stay per decal.
			property->SetMaterial(property->material, true);
			auto* material = static_cast<RE::BSLightingShaderMaterialBase*>(property->material);
			auto* set = RE::BSShaderTextureSet::CreateObject();
			WriteTextureNames(*set, a_record.material);
			material->textureSet.reset(set);
			// Native decal UVs span the projection box and clamp.
			material->textureClampMode = RE::BSGraphics::TextureAddressMode::kClamp_S_Clamp_T;
			property->LoadTextureSet(0);
			Tags().Assign(material, a_record.id, std::move(textures));
			property->SetFlag(Flag::kSkinned, true);
			property->SetFlag(Flag::kDynamicDecal, true);
			property->SetFlag(Flag::kZBufferWrite, false);
			// The engine sets mode-3 multiply; a PBR base color blends by alpha.
			if (auto* alpha = a_geometry.GetAlphaProperty())
				alpha->flags.flags = static_cast<std::uint16_t>((alpha->flags.flags & ~0x1FE) | 0xED);
			property->SetupGeometry(&a_geometry);
			a_geometry.properties[1].reset(property);
		}

		// The decal keeps no texture set, so the record is noted at construction.
		struct BSTempEffectGeometryDecal_Ctor
		{
			static RE::BSTempEffectGeometryDecal* thunk(RE::BSTempEffectGeometryDecal* a_this, RE::DECAL_CREATION_DATA& a_data, float a_lifetime, RE::BSTriShape* a_shape)
			{
				auto* decal = func(a_this, a_data, a_lifetime, a_shape);
				Pending().Set(decal, a_data.texSet ? FindTextureSetRecord(*a_data.texSet) : nullptr);
				return decal;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The decal geometry exists only after the engine projects it.
		struct BSTempEffectGeometryDecal_DecalProjection
		{
			static void thunk(RE::BSTempEffectGeometryDecal* a_this)
			{
				func(a_this);
				if (const auto* record = Pending().Take(a_this); record && a_this->decalGeometry)
					ShadeAsPbr(*a_this->decalGeometry, *record);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	bool InstallDecalHooks()
	{
		static bool ctor = false;
		static bool projection = false;
		return engine::EnsureDetourInstalled<BSTempEffectGeometryDecal_Ctor>(ctor, RE::ID::BSTempEffectGeometryDecal::Ctor, "BSTempEffectGeometryDecal::BSTempEffectGeometryDecal") &&
		       engine::EnsureDetourInstalled<BSTempEffectGeometryDecal_DecalProjection>(projection, RE::ID::BSTempEffectGeometryDecal::DecalProjection, "BSTempEffectGeometryDecal::DecalProjection");
	}
}
