#include "MaterialTagHooks.h"

#include "MaterialRegistry.h"
#include "MaterialTags.h"
#include "RecordTextures.h"
#include "Render/HookRegistry.h"
#include "TextureSetHooks.h"

#include "RE/B/BGSTextureSet.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSShaderData.h"

namespace cs::features::true_pbr
{
	namespace
	{
		struct BSLightingShaderMaterialBase_Dtor
		{
			static void thunk(RE::BSLightingShaderMaterialBase* a_material)
			{
				Tags().Erase(a_material);
				func(a_material);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Every lighting subclass override calls this base (OG, NG and AE).
		struct BSLightingShaderMaterialBase_CopyMembers
		{
			static void thunk(RE::BSLightingShaderMaterialBase* a_dest, const RE::BSShaderMaterial* a_source)
			{
				func(a_dest, a_source);
				if (Tags().Count() != 0)
					Tags().Inherit(a_dest, a_source);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Setup registers a unique material, so it is the one that renders.
		struct BSShaderData_SetupDataLightingShader
		{
			static void thunk(RE::BSShaderData* a_data, RE::BSLightingShaderProperty* a_property)
			{
				const char* path = a_data->materialPath.c_str();
				const bool named = path && *path;
				const auto* record = named ? Records().Find(path) : nullptr;
				// The engine's stand-in would glow; TruePBR.cpp:1347 skips it.
				if (record && a_property && !RequestRecordTexture(*record, PbrTexture::kEmissive, false))
					a_property->SetFlag(RE::BSShaderProperty::EShaderPropertyFlag::kGlowMap, false);
				func(a_data, a_property);
				if (!a_property || !a_property->material)
					return;
				if (named && !record)
					Tags().NoteForeignPath();
				if (!record && Tags().Count() == 0)
					return;
				// Loaded before Assign so no tag or registry lock is held across it.
				Tags().Assign(a_property->material, record ? record->id : RecordId{ 0 }, record ? RequestRecordTextures(*record) : RecordTextureSet{});
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// CreateGeometry passes each merged layer's TXST; layers past 3 are dropped.
		struct BSLightingShaderProperty_SetLandscapeTextureSet
		{
			static void thunk(RE::BSLightingShaderProperty* a_property, std::uint32_t a_layer, RE::BSTextureSet* a_set, RE::BSShaderData& a_data)
			{
				func(a_property, a_layer, a_set, a_data);
				if (!a_property || !a_property->material || a_layer >= engine::kPrepassRecordLayers)
					return;
				const auto* record = a_set ? FindTextureSetRecord(*static_cast<RE::BGSTextureSet*>(a_set)) : nullptr;
				if (!record && Tags().Count() == 0)
					return;
				// A layer whose RMAOS fails to load stays vanilla.
				RecordTextureSet textures;
				RecordId id = 0;
				if (record) {
					if (auto rmaos = RequestRecordTexture(*record, PbrTexture::kRmaos, false)) {
						// Upstream landscape reads no feature maps.
						textures[static_cast<std::size_t>(engine::PrepassRecordTexture::kDisplacement)] = RequestRecordTexture(*record, PbrTexture::kDisplacement, false);
						textures[static_cast<std::size_t>(engine::PrepassRecordTexture::kRmaos)] = std::move(rmaos);
						id = record->id;
					}
				}
				Tags().AssignLayer(a_property->material, a_layer, id, std::move(textures));
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	bool InstallMaterialTagHooks()
	{
		static bool dtor = false;
		static bool copy = false;
		static bool setup = false;
		static bool landscape = false;
		return engine::EnsureDetourInstalled<BSLightingShaderMaterialBase_Dtor>(dtor, RE::ID::BSLightingShaderMaterialBase::Dtor, "BSLightingShaderMaterialBase::~BSLightingShaderMaterialBase") &&
		       engine::EnsureDetourInstalled<BSLightingShaderMaterialBase_CopyMembers>(copy, RE::ID::BSLightingShaderMaterialBase::CopyMembers, "BSLightingShaderMaterialBase::CopyMembers") &&
		       engine::EnsureDetourInstalled<BSShaderData_SetupDataLightingShader>(setup, RE::ID::BSShaderData::SetupDataLightingShader, "BSShaderData::SetupDataLightingShader") &&
		       engine::EnsureDetourInstalled<BSLightingShaderProperty_SetLandscapeTextureSet>(landscape, RE::ID::BSLightingShaderProperty::SetLandscapeTextureSet, "BSLightingShaderProperty::SetLandscapeTextureSet");
	}
}
