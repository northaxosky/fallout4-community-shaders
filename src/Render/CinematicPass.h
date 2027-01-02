#pragma once

#include "Render/FrameState.h"

#include <cstdint>
#include <string_view>

namespace cs::engine
{
	inline bool CanOverrideGameDof(std::uint64_t a_frame) noexcept
	{
		const auto state = render::GetFrameState();
		return a_frame == state.engineFrame && !state.mainOrLoading && !state.paused &&
		       !render::IsAnyMenuOpen({ render::TrackedMenu::kPipboy, render::TrackedMenu::kSleepWait });
	}

	enum class CinematicPass : std::uint8_t
	{
		kNormal,
		kFade,
		kGamma,
		kDepth,
		kDepthFog,
		kBokeh,
		kBokehFog,
		kCount
	};

	constexpr CinematicPass GetCinematicPass(std::string_view a_source, std::string_view a_class, bool a_composite, bool a_fogged) noexcept
	{
		using enum CinematicPass;
		if (a_source == "ISHDR") {
			if (a_class == "BSImagespaceShaderHDRTonemapBlendCinematic")
				return kNormal;
			if (a_class == "BSImagespaceShaderHDRTonemapBlendCinematicFade")
				return kFade;
		} else if (a_source == "ISGamma" && a_class == "BSImagespaceShaderGammaCorrectLUT") {
			return kGamma;
		} else if (a_source == "ISDepthOfField") {
			// Leave distant blur and the water stencil's split-screen pass to Fallout 4.
			if (!a_fogged && a_class == "BSImagespaceShaderDepthOfField")
				return kDepth;
			if (a_fogged && a_class == "BSImagespaceShaderDepthOfFieldFogged")
				return kDepthFog;
		} else if (a_source == "ISBokehBlur" && a_composite && a_class == "BSImagespaceShaderBokehDepthOfFieldPass4") {
			return a_fogged ? kBokehFog : kBokeh;
		}
		return kCount;
	}
}
