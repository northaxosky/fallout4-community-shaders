#pragma once

#include "Render/TemporalRenderSettings.h"
#include "Settings/SettingsSchema.h"

namespace cs::features::frame_generation
{
	using Method = render::temporal::FrameGenerationMethod;

	struct Settings
	{
		std::uint32_t frameGenerationMethod = static_cast<std::uint32_t>(Method::kFSR3);
		bool frameGenerationAllowInMenus = false;
		bool frameGenerationInterpolateUi = false;
		bool frameLimitMode = true;
		std::uint32_t dlssgMode = 0;
		std::uint32_t dlssgFixedMultiplier = 2;
		float dlssgDynamicTargetFps = 0.0f;
		bool detailedDiagnostics = false;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "frame_generation_method", "Method: 0 Off, 1 FSR 3, 2 DLSS, 3 FSR 4; applies at the next launch.", &Settings::frameGenerationMethod,
				settings::Range{ 0u, static_cast<std::uint32_t>(Method::kFSR4) }, settings::ApplyTiming::kNextLaunch }
				.Help("Methods that can't run here are grayed out, with the reason."),
			settings::Field{ "frame_generation_allow_in_menus", "Allow generated frames in pause, main, loading, and Pip-Boy menus.", &Settings::frameGenerationAllowInMenus },
			settings::Field{ "frame_generation_interpolate_ui", "Interpolate the interface together with the scene.", &Settings::frameGenerationInterpolateUi }
				.Help("Keeps moving UI, such as floating markers, smooth. Fixed HUD parts can smear."),
			settings::Field{ "frameLimitMode", "With VSync off, cap real frames so generated output matches the display refresh rate.", &Settings::frameLimitMode }
				.Help("Limits real frames so the total matches your display, but never below 60 FPS. Only with VSync off. DLSS Dynamic uses its own target."),
			settings::Field{ "dlssg_mode", "DLSS-G mode: 0 fixed multiplier, 1 dynamic MFG.", &Settings::dlssgMode, settings::Range{ 0u, 1u } },
			settings::Field{ "dlssg_fixed_multiplier", "Fixed multiplier including the real frame; requests above the runtime maximum are rejected.", &Settings::dlssgFixedMultiplier,
				settings::Range{ 2u, std::numeric_limits<std::uint32_t>::max() } },
			settings::Field{ "dlssg_dynamic_target_fps", "Dynamic MFG target FPS; 0 selects the SDK display target, and VSync overrides custom targets.", &Settings::dlssgDynamicTargetFps,
				settings::Range{ 0.0f, std::numeric_limits<float>::max() } },
			settings::Field{ "detailed_diagnostics", "Keep a bounded in-memory phase trace for failure logs.", &Settings::detailedDiagnostics } }
	};
}
