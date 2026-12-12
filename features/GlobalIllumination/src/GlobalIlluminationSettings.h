#pragma once

#include "Render/Raytracing/ClientSettings.h"

namespace cs::features::global_illumination
{
	struct Settings : render::raytracing::ClientSettings
	{
		constexpr Settings() { Bounces = 2; }

		float ResolutionScale = 1.0f;

		float SHaRCSceneScale = 1.0f;
		int SHaRCAccumFrameNum = 10;
		int SHaRCStaleFrameNum = 64;
		float SHaRCRadianceScale = 1e3f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple_cat(
			render::raytracing::ClientFields<Settings>(),
			std::tuple{
				settings::Field{ "ResolutionScale", "Resolution Scale", &Settings::ResolutionScale, settings::Range{ 0.25f, 1.0f } }.Help("Internal raytracing resolution. Only the NRD denoisers use it."),
				settings::Field{ "SHaRCSceneScale", "SHaRC Scene Scale", &Settings::SHaRCSceneScale, settings::Range{ 0.01f, 100.0f } },
				settings::Field{ "SHaRCAccumFrameNum", "SHaRC Accumulation Frames", &Settings::SHaRCAccumFrameNum, settings::Range{ 1, 100 } },
				settings::Field{ "SHaRCStaleFrameNum", "SHaRC Stale Frames", &Settings::SHaRCStaleFrameNum, settings::Range{ 1, 256 } },
				settings::Field{ "SHaRCRadianceScale", "SHaRC Radiance Scale", &Settings::SHaRCRadianceScale, settings::Range{ 0.0f, 100000.0f } } })
	};
}
