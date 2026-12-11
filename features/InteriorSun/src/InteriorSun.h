#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "InteriorSunSettings.h"
#include "Settings/LiveSettings.h"

#include <optional>
#include <string>

namespace RE
{
	class BSRenderPass;
	class TESObjectREFR;
}

namespace cs::features
{
	// Sun shadows in interiors that set the native sunlight-shadows cell flags.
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

		void Load() override;
		void Prepass() override;
		void DrawSettings() override;

		// Shadow-map casters render two-sided unless skinned.
		void UpdateRasterStateCullMode(const RE::BSRenderPass* a_pass) const;
		void BeginShadowPass();
		void EndShadowPass();
		void BeginCommandBufferReplay();
		void EndCommandBufferReplay();
		// The player's sun term raycasts like an exterior.
		bool IsPlayerInInteriorWithSun(const RE::TESObjectREFR* a_ref) const;

	private:
		InteriorSun() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		void SetShadowDistance(bool a_interiorWithSun);

		settings::LiveSettings<interior_sun::kSchema> _live;
		const Settings& _settings = _live.Get();

		bool _interiorWithSun = false;
		bool _doubleSidedShadowPass = false;
		bool _rasterStatesSwapped = false;
		std::optional<float> _engineShadowDistance;
	};
}
