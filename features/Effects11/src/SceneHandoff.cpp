#include "SceneHandoff.h"

#include <array>
#include <nlohmann/json.hpp>

#include "Effects11.h"

namespace E11Handoff
{
	namespace
	{
		constexpr std::array<std::string_view, static_cast<size_t>(Feature::Count)> kShortNames{
			"ImageBasedLighting",
			"CloudShadows"
		};

		/** @brief An Effects 11 setting a feature replaces; an empty key covers its whole category. */
		struct E11Setting
		{
			Feature feature;
			std::string_view category;
			std::string_view key;
		};

		constexpr std::array kE11Settings{
			E11Setting{ Feature::IBL, "IMAGEBASEDLIGHTING", {} },
			E11Setting{ Feature::IBL, "EFFECT", "EnableImageBasedLighting" },
			E11Setting{ Feature::CloudShadows, "CLOUDSHADOWS", {} },
			E11Setting{ Feature::CloudShadows, "EFFECT", "EnableCloudShadows" },
		};

		/** @brief Whether CS replaces this feature's E11 settings. */
		bool ReplacesE11Settings(Feature feature)
		{
			// FO4: F4CS features are singletons, and there is no Procedural Aurora to make an exception for.
			return Effects11::GetSingleton()->IsHandedOff(feature);
		}
	}

	std::string_view GetShortName(Feature feature)
	{
		assert(feature < Feature::Count);
		return kShortNames[static_cast<size_t>(feature)];
	}

	std::optional<Feature> FromShortName(std::string_view shortName)
	{
		for (size_t i = 0; i < kShortNames.size(); ++i) {
			if (kShortNames[i] == shortName)
				return static_cast<Feature>(i);
		}
		return std::nullopt;
	}

	bool IsE11SettingHandedOff(std::string_view category, std::string_view key)
	{
		return std::ranges::any_of(kE11Settings, [&](const E11Setting& setting) {
			return setting.category == category && (setting.key.empty() || setting.key == key) && ReplacesE11Settings(setting.feature);
		});
	}

	nlohmann::json ToManifest()
	{
		auto manifest = nlohmann::json::object();
		for (size_t i = 0; i < kShortNames.size(); ++i) {
			if (Effects11::GetSingleton()->IsHandedOff(static_cast<Feature>(i)))
				manifest[std::string(kShortNames[i])] = true;
		}
		return manifest;
	}

	void ApplyManifest(const nlohmann::json& sceneControl)
	{
		for (size_t i = 0; i < kShortNames.size(); ++i) {
			bool handedOff = false;
			if (sceneControl.is_object()) {
				const auto entry = sceneControl.find(std::string(kShortNames[i]));
				handedOff = entry != sceneControl.end() && entry->is_boolean() && entry->get<bool>();
			}
			Effects11::GetSingleton()->SetHandedOff(static_cast<Feature>(i), handedOff);
		}
	}
}
