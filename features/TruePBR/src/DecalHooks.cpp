#include "DecalHooks.h"

#include "../Shaders/FO4/TruePBR/Record.h"
#include "Log.h"
#include "MaterialTags.h"
#include "RecordTextures.h"
#include "Render/Engine.h"
#include "Render/HookRegistry.h"
#include "Render/PrepassExtraTargets.h"
#include "ShaderDataSwap.h"
#include "TextureSetHooks.h"

#include "RE/B/BSDFCompositeShader.h"
#include "RE/B/BSDeferredDecal.h"
#include "RE/B/BSGeometry.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSShaderTextureSet.h"
#include "RE/B/BSTempEffectGeometryDecal.h"
#include "RE/B/BSTriShape.h"
#include "RE/D/DECAL_CREATION_DATA.h"
#include "RE/N/NiAlphaProperty.h"
#include "RE/N/NiTexture.h"

#include <atomic>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace cs::features::true_pbr
{
	namespace
	{
		using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
		using RE::BSDeferredDecal::BSDFDecal;

		auto* L = cs::log::Get("cs.feature.truepbr");

		// The engine never fills handle 5; the RMAOS there joins the group key.
		constexpr std::size_t kRmaosHandle = 5;
		constexpr std::uint32_t kRmaosSlot = 12;

		DecalShadingEnabled g_shadingEnabled = nullptr;
		// Render thread only.
		RecordId g_groupRecord = 0;
		std::atomic_flag g_keyMismatchWarned;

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

		// Slot 7's request arguments, as InitializeNonSkinnedDecal passes them.
		void AttachRmaos(BSDFDecal& a_decal, const MaterialRecord& a_record)
		{
			const auto& path = a_record.material.Texture(PbrTexture::kRmaos);
			RE::BSTextureDB::RHandleType handle{};
			if (RE::BSTextureDB::Request(path.c_str(), handle, true, false, 0, 0, false, false, true) == 1 || !handle.entry)
				return;
			const auto expected = TextureRequestID(path.c_str());
			if (expected && handle.entry->name != *expected && !g_keyMismatchWarned.test_and_set())
				L->warn("TruePBR decal RMAOS '{}' resolved to a different texture entry; its decals stay vanilla.", path);
			a_decal.textureHandles[kRmaosHandle].entry = std::exchange(handle.entry, nullptr);
		}

		// The texture set exists only at construction; handle 5 carries it on.
		struct BSDFDecal_Ctor
		{
			static BSDFDecal* thunk(BSDFDecal* a_this, const RE::NiPoint3& a_origin, const RE::NiMatrix3& a_projection, RE::DECAL_CREATION_DATA& a_data, RE::BSTextureDB::RHandleType* a_handles, std::uint16_t a_stencilRef)
			{
				auto* decal = func(a_this, a_origin, a_projection, a_data, a_handles, a_stencilRef);
				// A queued request for a missing file never loads and hides the decal.
				const auto* record = a_data.texSet ? FindTextureSetRecord(*a_data.texSet) : nullptr;
				if (record && RequestRecordTexture(*record, PbrTexture::kRmaos, false))
					AttachRmaos(*decal, *record);
				return decal;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Restored decals carry only their handles, so the key is their IDs.
		const MaterialRecord* FindGroupRecord(const BSDFDecal& a_first)
		{
			const auto* base = a_first.textureHandles[0].entry;
			const auto* normal = a_first.textureHandles[1].entry;
			const auto* rmaos = a_first.textureHandles[kRmaosHandle].entry;
			return base && normal && rmaos ? FindDecalRecord({ base->name, normal->name, rmaos->name }) : nullptr;
		}

		// Mirrors the engine's handle 7 write to t12 with the RMAOS.
		bool BindRmaos(BSDFDecal& a_first)
		{
			RE::NiPointer<RE::NiTexture> texture;
			RE::BSTextureDB::GetTextureFromHandle(texture, a_first.textureHandles[kRmaosHandle]);
			if (!texture || !texture->rendererTexture)
				return false;
			engine::SetPixelShaderTexture(kRmaosSlot, *texture->rendererTexture, RE::BSGraphics::TextureAddressMode::kClamp_S_Clamp_T, RE::BSGraphics::TextureFilterMode::kAniso);
			return true;
		}

		// One call per group; every member shares the first decal's handles.
		struct BSDFCompositeShader_SetupDecalGeometry
		{
			static bool thunk(RE::BSDFCompositeShader* a_this, BSDFDecal* a_first, std::uint32_t a_startIndex, bool a_decalProjNormal)
			{
				const bool began = func(a_this, a_first, a_startIndex, a_decalProjNormal);
				const auto* record = began && a_first && g_shadingEnabled() ? FindGroupRecord(*a_first) : nullptr;
				const bool pbr = record && BindRmaos(*a_first);
				// A PBR base color blends by alpha, as 5C forces for skinned decals.
				if (pbr && a_first->multiplicative)
					engine::SetAlphaBlendMode(RE::BSGraphics::AlphaBlendMode::kAlpha);
				g_groupRecord = pbr ? record->id : RecordId{ 0 };
				engine::SetPrepassBlendedClass(pbr ? static_cast<std::uint8_t>(TruePBRRecord::ClassTag) : 0);
				return began;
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

	bool InstallDecalHooks(DecalShadingEnabled a_enabled)
	{
		static bool ctor = false;
		static bool projection = false;
		static bool deferredCtor = false;
		static bool setup = false;
		g_shadingEnabled = a_enabled;
		return engine::EnsureDetourInstalled<BSTempEffectGeometryDecal_Ctor>(ctor, RE::ID::BSTempEffectGeometryDecal::Ctor, "BSTempEffectGeometryDecal::BSTempEffectGeometryDecal") &&
		       engine::EnsureDetourInstalled<BSTempEffectGeometryDecal_DecalProjection>(projection, RE::ID::BSTempEffectGeometryDecal::DecalProjection, "BSTempEffectGeometryDecal::DecalProjection") &&
		       engine::EnsureDetourInstalled<BSDFDecal_Ctor>(deferredCtor, RE::ID::BSDeferredDecal::BSDFDecal::Ctor, "BSDeferredDecal::BSDFDecal::BSDFDecal") &&
		       engine::EnsureDetourInstalled<BSDFCompositeShader_SetupDecalGeometry>(setup, RE::ID::BSDFCompositeShader::SetupDecalGeometry, "BSDFCompositeShader::SetupDecalGeometry");
	}

	RecordId DecalGroupRecord() noexcept
	{
		return g_groupRecord;
	}
}
