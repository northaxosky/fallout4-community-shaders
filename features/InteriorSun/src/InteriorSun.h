#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "InteriorSunSettings.h"
#include "RoomLighting.h"
#include "Settings/LiveSettings.h"
#include "World/FormProfileRegistry.h"

#include <optional>
#include <string>
#include <unordered_map>

namespace RE
{
	class BSRenderPass;
	class TESObjectCELL;
	class TESObjectREFR;
}

namespace cs::features
{
	// Sun shadows and light balance in interiors with the sunlight cell flags.
	class InteriorSun : public Feature
	{
	public:
		using Settings = interior_sun::Settings;

		static InteriorSun* GetSingleton();

		std::string_view GetName() const override { return "InteriorSun"; }
		std::string_view GetDisplayName() const override { return "Interior Sun"; }
		std::string GetCategory() const override { return FeatureCategories::kLighting; }
		std::string GetFeatureSummary() const override
		{
			return "Allows for the sun and moon to cast light and shadows into interior spaces.";
		}
		// Upstream ships it as a core feature.
		bool DefaultLoaded() const override { return true; }

		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void Prepass() override;
		void DrawSettings() override;
		profiles::Profiles* GetCellProfiles() override { return &_cells; }

		// Shadow-map casters render two-sided unless skinned.
		void UpdateRasterStateCullMode(const RE::BSRenderPass* a_pass) const;
		void BeginShadowPass();
		void EndShadowPass();
		void BeginCommandBufferReplay();
		void EndCommandBufferReplay();
		// The player's sun term raycasts like an exterior.
		bool IsPlayerInInteriorWithSun(const RE::TESObjectREFR* a_ref) const;
		// Before the engine detaches the current interior; null for an exterior.
		void OnInteriorChanging(RE::TESObjectCELL* a_next);

	private:
		InteriorSun() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		void SetShadowDistance(bool a_interiorWithSun);
		void SetSunlightFlags(RE::TESObjectCELL& a_cell);

		settings::LiveSettings<interior_sun::kSchema> _live;
		const Settings& _settings = _live.Get();
		profiles::Registry<std::remove_cv_t<decltype(interior_sun::kCellSchema)>> _cells{
			"cell", interior_sun::kCellSchema, interior_sun::kCellVariables, interior_sun::kShippedCells
		};
		// The live settings with the current interior's overrides.
		Settings _cellSettings;
		interior_sun::RoomLighting _lighting;
		// Stock flags of the interiors an override lit, by form ID.
		std::unordered_map<std::uint32_t, std::uint32_t> _stockCellFlags;

		bool _interiorWithSun = false;
		bool _doubleSidedShadowPass = false;
		bool _rasterStatesSwapped = false;
		std::optional<float> _engineShadowDistance;
	};
}
