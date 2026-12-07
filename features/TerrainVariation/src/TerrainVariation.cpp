#include "TerrainVariation.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/ObjectLOD.h"
#include "Render/OverlayShape.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderSubclassHooks.h"
#include "Render/SharedData.h"
#include "Telemetry/Telemetry.h"

#include "RE/B/BSGeometry.h"
#include "RE/B/BSGraphics.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSRenderPass.h"
#include "RE/N/NiRTTI.h"
#include "RE/N/NiTexture.h"
#include "RE/T/TESDataHandler.h"
#include "RE/T/TESLandTexture.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.terrainvariation");

		// FO4: natural folders hold mesh textures that tile like the terrain's.
		constexpr std::array<std::string_view, 5> kNaturalFolders{
			"landscape/rocks/", "landscape/dlc06rocks/", "landscape/ground/", "landscape/trees/", "landscape/dirtcliffs/"
		};
		// FO4: man-made sets and the river-stone atlas tile poorly on meshes.
		constexpr std::array<std::string_view, 7> kExcludedFolders{
			"landscape/roads/", "landscape/pier/", "landscape/grass/", "landscape/plants/", "landscape/glowingseaash/", "landscape/rrtracks/", "landscape/sinkhole/"
		};
		constexpr std::array<std::string_view, 2> kExcludedStems{ "rockriverstones", "stonewall" };

		std::string CanonicaliseTexturePath(std::string_view a_path)
		{
			std::string canonical(a_path);
			for (auto& character : canonical) {
				character = character == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
			}

			if (canonical.starts_with("data/")) {
				canonical.erase(0, 5);
			}
			if (canonical.starts_with("textures/")) {
				canonical.erase(0, 9);
			}

			return canonical;
		}

		std::string_view GetFileName(std::string_view a_canonical)
		{
			const auto separator = a_canonical.rfind('/');
			return separator == std::string_view::npos ? a_canonical : a_canonical.substr(separator + 1);
		}

		// Covers textures/landscape/ and prefixed copies such as textures/pbr/landscape/
		bool IsInLandscapeDirectory(std::string_view a_canonical)
		{
			return a_canonical.starts_with("landscape/") || a_canonical.find("/landscape/") != std::string_view::npos;
		}

		std::string_view StripDLCFolder(std::string_view a_canonical)
		{
			if (a_canonical.size() > 6 && a_canonical.starts_with("dlc0") && std::isdigit(static_cast<unsigned char>(a_canonical[4])) && a_canonical[5] == '/') {
				a_canonical.remove_prefix(6);
			}
			return a_canonical;
		}

		bool StartsWithAny(std::string_view a_text, std::span<const std::string_view> a_prefixes)
		{
			return std::ranges::any_of(a_prefixes, [&](std::string_view a_prefix) { return a_text.starts_with(a_prefix); });
		}

		bool IsExcludedLandscapePath(std::string_view a_canonical)
		{
			return StartsWithAny(StripDLCFolder(a_canonical), kExcludedFolders) || StartsWithAny(GetFileName(a_canonical), kExcludedStems);
		}

		// Guards the land texture sets, meshTextureCache and meshTextureKeepAlive.
		std::shared_mutex meshTextureMutex;
		// Canonical diffuse paths of every land texture record, relative to textures/.
		std::unordered_set<std::string> landscapeDiffusePaths;
		// File names of those diffuses, matched under any landscape/ directory.
		std::unordered_set<std::string> landscapeDiffuseFileNames;
		// Keyed on the interned BSFixedString pointer of a diffuse texture name.
		std::unordered_map<const char*, bool> meshTextureCache;
		// Keeps every cached key interned so its pointer cannot be recycled.
		std::vector<RE::BSFixedString> meshTextureKeepAlive;

		bool IsLandscapeDiffuseTexture(const RE::BSFixedString& a_name)
		{
			const auto key = a_name.c_str();
			if (key == nullptr || *key == '\0') {
				return false;
			}

			{
				const std::shared_lock lock(meshTextureMutex);
				if (auto it = meshTextureCache.find(key); it != meshTextureCache.end()) {
					return it->second;
				}
			}

			const std::unique_lock lock(meshTextureMutex);
			auto [it, inserted] = meshTextureCache.try_emplace(key, false);
			if (inserted) {
				// Landscape textures qualify wherever they live; mesh copies match by file name.
				const auto canonical = CanonicaliseTexturePath(key);
				const bool landTexture = landscapeDiffusePaths.contains(canonical) ||
				                         (IsInLandscapeDirectory(canonical) && landscapeDiffuseFileNames.contains(std::string(GetFileName(canonical))));
				it->second = !IsExcludedLandscapePath(canonical) && (landTexture || StartsWithAny(StripDLCFolder(canonical), kNaturalFolders));
				meshTextureKeepAlive.push_back(a_name);
			}

			return it->second;
		}

		// FO4: baked records are immutable, so the shader gates enableMeshSupport.
		bool IsLandscapeTexturedMesh(cs::engine::PrepassDrawContext& a_draw) noexcept
		{
			auto* pass = a_draw.pass;
			auto* geometry = pass->GetGeometry();
			auto* lightProperty = netimmerse_cast<RE::BSLightingShaderProperty*>(pass->GetShaderProperty());
			if (!geometry || !lightProperty || a_draw.InObjectLOD() || cs::engine::IsOverlayShape(pass)) {
				return false;
			}

			using enum RE::BSShaderProperty::EShaderPropertyFlag;
			if (lightProperty->flags.any(kMultiTextureLandscape, kLODLandscape)) {
				return false;
			}

			// Offsetting a UV only makes sense under wrap addressing
			const auto* material = static_cast<const RE::BSLightingShaderMaterialBase*>(lightProperty->material);
			if (material == nullptr || material->textureClampMode != RE::BSGraphics::TextureAddressMode::kWrap_S_Wrap_T) {
				return false;
			}

			const auto* baseTexture = lightProperty->GetBaseTexture();
			return baseTexture != nullptr && IsLandscapeDiffuseTexture(baseTexture->name);
		}
	}

	TerrainVariation* TerrainVariation::GetSingleton()
	{
		static TerrainVariation instance;
		return &instance;
	}

	void TerrainVariation::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Terrain Variation shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassLaneComponent::kY, &IsLandscapeTexturedMesh)) {
			FailLoad("Terrain Variation prepass draw classifier installation failed.");
			return;
		}
	}

	void TerrainVariation::OnDataLoaded()
	{
		auto* dataHandler = RE::TESDataHandler::GetSingleton();
		if (!dataHandler) {
			L->warn("No data handler; mesh support matches the natural landscape folders only");
			return;
		}

		const std::unique_lock lock(meshTextureMutex);
		landscapeDiffusePaths.clear();
		landscapeDiffuseFileNames.clear();
		meshTextureCache.clear();
		meshTextureKeepAlive.clear();

		const auto& landTextures = dataHandler->GetFormArray<RE::TESLandTexture>();
		for (const auto* landTexture : landTextures) {
			const auto* textureSet = landTexture ? landTexture->textureSet : nullptr;
			const char* path = textureSet ? textureSet->textures[0].textureName.c_str() : nullptr;
			if (path == nullptr || *path == '\0')
				continue;
			auto canonical = CanonicaliseTexturePath(path);
			landscapeDiffuseFileNames.emplace(GetFileName(canonical));
			landscapeDiffusePaths.insert(std::move(canonical));
		}
		L->info("Collected {} landscape diffuse texture paths ({} file names) from {} land texture records", landscapeDiffusePaths.size(), landscapeDiffuseFileNames.size(), landTextures.size());
	}

	void TerrainVariation::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed));
		cs::engine::WritePrepassLaneTelemetry(a_sink, cs::engine::PrepassLaneComponent::kY, "mesh");
	}

	bool TerrainVariation::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no Terrain Variation settings");
	}

	void TerrainVariation::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB& a_fo4)
	{
		if (!_injectionsOperational.load(std::memory_order_acquire))
			return;
		a_fo4.EnabledTerrainVariation = 1u;
		a_feature.terrainVariationSettings.enableLODTerrainTilingFix = _settings.enableLODTerrainTilingFix ? 1u : 0u;
		a_feature.terrainVariationSettings.enableMeshSupport = _settings.enableMeshSupport ? 1u : 0u;
	}

	void TerrainVariation::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "terrain-variation-coverage", "Coverage" }; section) {
			field(&Settings::enableLODTerrainTilingFix);
			field(&Settings::enableMeshSupport);
		}
	}

	namespace
	{
		cs::AutoRegister<TerrainVariation> _autoRegister;
	}
}
