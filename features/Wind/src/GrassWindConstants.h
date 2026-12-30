#pragma once

#include <cstdint>

namespace cs::features::wind
{
	inline constexpr std::uint32_t kGustTableSize = 64;
	// Seconds on each side of now; GrassWind.hlsli hard-codes both sizes.
	inline constexpr float kGustTableHalfWindow = 8.0f;

	// Mirrors GrassWindParams in GrassWind.hlsli.
	struct alignas(16) GrassWindCB
	{
		float Gust = 0.0f;
		float Flutter = 0.0f;
		float FlutterPhase = 0.0f;
		float FlutterPrevPhase = 0.0f;
		// Unit wind direction, then seconds of delay per world unit along it.
		float FrontParams[3]{};
		float RippleScale = 1.0f;
		float GustTable[kGustTableSize]{};
		float StormWave = 0.0f;
		float StormVariation = 0.0f;
		float GustPrevSeconds = 0.0f;
		float GrassWindPad1 = 0.0f;
	};
	static_assert(sizeof(GrassWindCB) == 304);
}
