#include "SceneHandoff.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <nlohmann/json.hpp>

namespace E11Handoff
{
	namespace
	{
		std::array<std::atomic_bool, static_cast<size_t>(Feature::Count)> activeHandoffs{};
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
	}

	bool IsHandedOff(Feature feature)
	{
		assert(feature < Feature::Count);
		return activeHandoffs[static_cast<size_t>(feature)].load(std::memory_order_relaxed);
	}

	void SetHandedOff(Feature feature, bool value)
	{
		assert(feature < Feature::Count);
		activeHandoffs[static_cast<size_t>(feature)].store(value, std::memory_order_relaxed);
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
			return setting.category == category && (setting.key.empty() || setting.key == key) && IsHandedOff(setting.feature);
		});
	}

	nlohmann::json ToManifest()
	{
		auto manifest = nlohmann::json::object();
		for (size_t i = 0; i < kShortNames.size(); ++i) {
			if (IsHandedOff(static_cast<Feature>(i)))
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
			SetHandedOff(static_cast<Feature>(i), handedOff);
		}
	}
}
