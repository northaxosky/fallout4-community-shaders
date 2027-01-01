#ifndef FO4_PERMUTATION_HLSLI
#define FO4_PERMUTATION_HLSLI

// FO4: b4 is PerFrame, so the per-draw descriptor uses b8.
namespace Permutation
{
	namespace ExtraFlags
	{
		static const uint InWorld = (1 << 0);
		static const uint IsSun = (1 << 4);
		static const uint SourceAlphaBlend = (1 << 8);
		static const uint Glass = (1 << 9);
		static const uint IsMoon = (1 << 11);
		static const uint IsSunGlare = (1 << 17);
	}

	cbuffer PerShader : register(b8)
	{
		uint ExtraShaderDescriptor;
		float EffectRadius;
		uint WeatherDrawIndex;
		uint PerShaderPad;
	};
}
#endif
