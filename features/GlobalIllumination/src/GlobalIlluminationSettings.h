#pragma once

#include "Render/Raytracing/ClientSettings.h"

namespace cs::features::global_illumination
{
	struct Settings : render::raytracing::ClientSettings
	{
		float ResolutionScale = 1.0f;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple_cat(
			render::raytracing::ClientFields<Settings>(),
			std::tuple{
				settings::Field{ "ResolutionScale", "Resolution Scale", &Settings::ResolutionScale, settings::Range{ 0.25f, 1.0f } }.Help("Internal raytracing resolution. Only the NRD denoisers use it.") })
	};
}
