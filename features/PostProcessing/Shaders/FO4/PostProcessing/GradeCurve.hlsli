// FO4 registers one cinematic shader per draw. Both grade paths evaluate the same curve.
float3 SelectCurve(float3 color);
#define TONEMAP_FUNC SelectCurve
#include "FO4/PostProcessing/ColorGrading/colorgrading.hlsl"

float3 CalibratedGT7(float3 scene)
{
	// Match the game's near-black slope and 18% grey (0.128 linear at Param.w = 0.02).
	// Scale all channels together so bright colours keep their hue going into GT7.
	const float3 luma = float3(0.2126, 0.7152, 0.0722);
	float3 calibrated = scene * (0.77 / (1.0 + 0.45 * dot(scene, luma)));

	GT7ToneMapper mapper = initializeSDR();
	mapper.curve.toeStrength = 1.0;  // The input already has Fallout 4's shadow response.
	float3 input = Color::BT709ToBT2020(calibrated) * mapper.framebufferLuminanceTarget;
	float3 mapped = applyGT7ToneMapping(mapper, input);
	float3 color = CorrectOutOfRangeColor(Color::BT2020ToBT709(mapped), luma);

	// BT.2020 highlights can exceed the BT.709 gamut. Ease the last 20% of
	// available chroma towards the boundary without changing luminance.
	float luminance = saturate(dot(color, luma));
	float chroma = max(color.r, max(color.g, color.b)) - luminance;
	float room = 1.0 - luminance;
	float knee = 0.8 * room;
	if (chroma > knee) {
		float width = room - knee;
		float excess = chroma - knee;
		float compressed = knee + width * excess / (width + excess);
		color = lerp(luminance, color, compressed / chroma);
	}
	return saturate(color);
}

float3 SelectCurve(float3 color)
{
	// The cinematic constants come from FO4's draw, leaving these lanes free in ColorCB.
	[branch] switch ((uint)cinematic.w)
	{
	case 0:
		return Reinhard(color);
	case 1:
		return ReinhardExt(color);
	case 2:
		return HejlBurgessDawsonFilmic(color);
	case 3:
		return AldridgeFilmic(color);
	case 4:
		return LottesFilmic(color);
	case 5:
		return DayFilmic(color);
	case 6:
		return UchimuraFilmic(color);
	case 7:
		return AgxMinimal(color);
	case 8:
		return MelonTonemap(color);
	case 9:
		return KajiyaTonemap(color);
	case 10:
		return enableHDR ? GT7ToneMapping(color) : CalibratedGT7(color * tonemapParams[0].x);
	case 11:
		return PsychoVTonemap(color);
	case 12:
		return NeutwoTonemap(color);
	case 13:
		return ACESTonemap(color);
	case 14:
		return FrostbiteTonemap(color);
	case 15:
		return HermiteSplineTonemap(color);
	case 16:
		return OpenDRTTransform(color);
	default:
		return GT7ToneMapping(color);
	}
}

float3 EvaluateGrade(float3 scene)
{
	float3 color;
	// Avoid a log and Oklab round trip for the original FO4 grade.
	[branch] if (cinematic.x > 0.0)
		color = SelectCurve(scene);
	else
	{
		bool useWhite;
		float3x3 white = GetWhiteBalanceMatrix(useWhite);
		color = ColorGrading(scene, white, useWhite, OklchControlsActive(), (uint)cinematic.z);
	}
	return all(isfinite(color)) ? clamp(color, 0.0, 65504.0) : 0.0;
}
