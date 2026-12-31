#pragma once

#include "Settings/SettingsSchema.h"

#include <cstdint>

namespace cs::features::hdr_display
{
	inline constexpr std::uint32_t kPaperWhiteMin = 80;
	inline constexpr std::uint32_t kPaperWhiteMax = 500;
	inline constexpr std::uint32_t kPeakNitsMin = 400;
	inline constexpr std::uint32_t kPeakNitsMax = 10000;

	struct Settings
	{
		// Seeded from the display on first run; the user owns it afterwards.
		bool enableHDR = false;
		std::uint32_t paperWhite = 203;
		std::uint32_t peakNits = 1000;
		float uiBrightness = 1.0f;
		bool autoDetected = false;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "enableHDR", "Enable HDR", &Settings::enableHDR }.Help("Needs an HDR display. Off shows the normal SDR picture."),
			settings::Field{ "paperWhite", "Paper white", &Settings::paperWhite, settings::Range{ kPaperWhiteMin, kPaperWhiteMax } }.Help("How bright white and the menus are, in nits."),
			settings::Field{ "peakNits", "Peak brightness", &Settings::peakNits, settings::Range{ kPeakNitsMin, kPeakNitsMax } }.Help("The brightest your display can get, in nits."),
			settings::Field{ "uiBrightness", "Interface brightness", &Settings::uiBrightness, settings::Range{ 0.5f, 5.0f } }.Help("Interface brightness multiplier."),
			settings::Field{ "autoDetected", "HDR display detected on first run", &Settings::autoDetected } }
	};
}
