#pragma once

#include "Settings/SettingsSchema.h"

#include <array>
#include <cmath>

namespace cs::features::post_processing
{
	struct Parameter
	{
		std::string_view label;
		float minimum;
		float maximum;
		bool integral = false;

		float Limit(float value) const noexcept
		{
			const auto bounded = std::clamp(value, minimum, maximum);
			return integral ? std::round(bounded) : bounded;
		}
	};

	struct Curve
	{
		settings::Float8 defaults;
		std::array<Parameter, 7> controls{};
	};

	enum class CurveId : unsigned
	{
		kReinhard,
		kReinhardExt,
		kHejl,
		kAldridge,
		kLottes,
		kDay,
		kUchimura,
		kAgX,
		kMelon,
		kKajiya,
		kGT7,
		kPsychoV,
		kNeutwo,
		kACES,
		kFrostbite,
		kHermite,
		kOpenDRT,
		kOriginalGT7
	};
	inline constexpr std::array kCurves{
		settings::Choice<CurveId>{ "Reinhard", CurveId::kReinhard },
		settings::Choice<CurveId>{ "Reinhard Extended", CurveId::kReinhardExt },
		settings::Choice<CurveId>{ "Hejl Burgess-Dawson Filmic", CurveId::kHejl },
		settings::Choice<CurveId>{ "Aldridge Filmic", CurveId::kAldridge },
		settings::Choice<CurveId>{ "Lottes Filmic/AMD Curve", CurveId::kLottes },
		settings::Choice<CurveId>{ "Day Filmic/Insomniac Curve", CurveId::kDay },
		settings::Choice<CurveId>{ "Uchimura/Grand Turismo Curve", CurveId::kUchimura },
		settings::Choice<CurveId>{ "AgX Minimal", CurveId::kAgX },
		settings::Choice<CurveId>{ "Melon", CurveId::kMelon },
		settings::Choice<CurveId>{ "Kajiya", CurveId::kKajiya },
		settings::Choice<CurveId>{ "GT7", CurveId::kGT7 },
		settings::Choice<CurveId>{ "PsychoV", CurveId::kPsychoV },
		settings::Choice<CurveId>{ "Neutwo", CurveId::kNeutwo },
		settings::Choice<CurveId>{ "ACES", CurveId::kACES },
		settings::Choice<CurveId>{ "Frostbite", CurveId::kFrostbite },
		settings::Choice<CurveId>{ "Hermite Spline", CurveId::kHermite },
		settings::Choice<CurveId>{ "OpenDRT", CurveId::kOpenDRT },
		settings::Choice<CurveId>{ "GT7 (original)", CurveId::kOriginalGT7 }
	};

	inline constexpr std::array kCurveParams{
		Curve{ { 1, 0, 0, 0 } },
		Curve{ { 1, 2, 0, 0 }, {
								   Parameter{ "White point", 0, 10 },
							   } },
		Curve{ { 1, 0, 0, 0 } },
		Curve{ { 1, 0.19f, 0, 0 }, {
									   Parameter{ "Cutoff", 0, 0.5f },
								   } },
		Curve{ { 1, 1.6f, 0.977f, 8, 0.18f, 0.267f, 0, 0 }, {
																Parameter{ "Contrast", 1, 2 },
																Parameter{ "Shoulder", 0.01f, 2 },
																Parameter{ "Maximum HDR value", 1, 10 },
																Parameter{ "Input mid-level", 0, 1 },
																Parameter{ "Output mid-level", 0, 1 },
															} },
		Curve{ { 1, 0, 2, 0.3f, 0.8f, 0.7f, 0, 0 }, {
														Parameter{ "Black point", 0, 5 },
														Parameter{ "White point", 0, 5 },
														Parameter{ "Cross-over point", 0, 5 },
														Parameter{ "Shoulder strength", 0, 1 },
														Parameter{ "Toe strength", 0, 1 },
													} },
		Curve{ { 1, 1, 1, 0.22f, 0.4f, 1.33f, 0, 0 }, {
														  Parameter{ "Max brightness", 0.01f, 2 },
														  Parameter{ "Contrast", 0, 5 },
														  Parameter{ "Linear section start", 0, 1 },
														  Parameter{ "Linear section length", 0.01f, 0.99f },
														  Parameter{ "Black tightness shape", 1, 3 },
														  Parameter{ "Black tightness offset", 0, 1 },
													  } },
		Curve{ { 1, 1, 1, 0, 1, 0, 0, 0 }, {
											   Parameter{ "Slope", 0, 2 },
											   Parameter{ "Power", 0, 2 },
											   Parameter{ "Offset", -1, 1 },
											   Parameter{ "Saturation", 0, 2 },
										   } },
		Curve{ { 1, 0, 0, 0 } },
		Curve{ { 1, 0, 0, 0 } },
		Curve{ { 1, 0, 1000, 0 } },
		Curve{ { 1, 1, 1, 1, 1, 1, 1, 1 }, {
											   Parameter{ "Highlights", 0, 2 },
											   Parameter{ "Shadows", 0, 2 },
											   Parameter{ "Contrast", 0.01f, 2 },
											   Parameter{ "Saturation", 0, 2 },
											   Parameter{ "Cone response", 0, 2 },
											   Parameter{ "Gamut compression", 0, 1 },
											   Parameter{ "Compression", 0, 2 },
										   } },
		Curve{ { 1, 100, 0, 0 }, {
									 Parameter{ "Clip point", 1, 100 },
								 } },
		Curve{ { 1, 0.0001f, 0, 0 }, {
										 Parameter{ "Min luminance", 0.0001f, 1 },
									 } },
		Curve{ { 1, 0.25f, 0.3f, 0.6f }, {
											 Parameter{ "Rolloff start", 0, 1 },
											 Parameter{ "Saturation boost", 0, 1 },
											 Parameter{ "Hue correction", 0, 1 },
										 } },
		Curve{ { 1, 100, 0, 0 }, {
									 Parameter{ "White clip", 1, 500 },
								 } },
		Curve{ { 1 } },
		Curve{ { 1, 0, 1000, 0 } },
	};
	static_assert(kCurves.size() == kCurveParams.size());

	// FO4's schema supports eight floats per row. Keep the layout of OpenDRTConfig.hlsli.
	inline constexpr std::array kDrtParams{
		Parameter{ "", 0, 0, true },
		Parameter{ "", 0, 0, true },
		Parameter{ "Clamp", 0, 1, true },
		Parameter{ "Surround", 0, 2, true },
		Parameter{ "Display peak luminance", 100, 1000 },
		Parameter{ "HDR grey boost", 0, 1 },
		Parameter{ "HDR purity", 0, 1 },
		Parameter{ "Display grey luminance", 3, 25 },
		Parameter{ "Contrast", 1, 2 },
		Parameter{ "Shoulder clip", 0, 1 },
		Parameter{ "Toe", 0, 0.1f },
		Parameter{ "Offset", 0, 0.02f },
		Parameter{ "Enable contrast high", 0, 1, true },
		Parameter{ "Contrast high", -1, 1 },
		Parameter{ "Contrast high pivot", 0, 4 },
		Parameter{ "Contrast high strength", 0, 4 },
		Parameter{ "Enable contrast low", 0, 1, true },
		Parameter{ "Contrast low", 0, 3 },
		Parameter{ "Contrast low width", 0, 2 },
		Parameter{ "Creative white", 0, 5, true },
		Parameter{ "Creative white limit", 0, 1 },
		Parameter{ "Render space strength", 0, 0.6f },
		Parameter{ "Render space weight R", 0, 0.8f },
		Parameter{ "Render space weight B", 0, 0.8f },
		Parameter{ "Enable purity compress high", 0, 1, true },
		Parameter{ "Purity limit low", 0, 1 },
		Parameter{ "Purity limit low R", 0, 1 },
		Parameter{ "Purity limit low G", 0, 1 },
		Parameter{ "Purity limit low B", 0, 1 },
		Parameter{ "Purity limit high", 0, 1 },
		Parameter{ "Purity limit high R", 0, 1 },
		Parameter{ "Purity limit high B", 0, 1 },
		Parameter{ "Enable purity softclip", 0, 1, true },
		Parameter{ "Purity softclip C", 0, 0.25f },
		Parameter{ "Purity softclip M", 0, 0.25f },
		Parameter{ "Purity softclip Y", 0, 0.25f },
		Parameter{ "Enable mid purity", 0, 1, true },
		Parameter{ "Mid purity low", 0, 2 },
		Parameter{ "Mid purity low range", 0, 1 },
		Parameter{ "Mid purity low strength", 0.1f, 1 },
		Parameter{ "Mid purity high", -0.9f, 0 },
		Parameter{ "Mid purity high range", 0, 1 },
		Parameter{ "Mid purity high strength", 0.1f, 1 },
		Parameter{ "Enable brilliance", 0, 1, true },
		Parameter{ "Brilliance", -6, 2 },
		Parameter{ "Brilliance R", -6, 2 },
		Parameter{ "Brilliance G", -6, 2 },
		Parameter{ "Brilliance B", -6, 2 },
		Parameter{ "Brilliance range", 0, 1 },
		Parameter{ "Brilliance strength", 0, 1 },
		Parameter{ "Enable post brilliance", 0, 1, true },
		Parameter{ "Brilliance post", -1, 0 },
		Parameter{ "Post brilliance R", -3, 0 },
		Parameter{ "Post brilliance G", -3, 0 },
		Parameter{ "Post brilliance B", -3, 0 },
		Parameter{ "Enable hue contrast", 0, 1, true },
		Parameter{ "Hue contrast R", 0, 2 },
		Parameter{ "Hue contrast R range", 0, 1 },
		Parameter{ "Enable hueshift RGB", 0, 1, true },
		Parameter{ "Hueshift R", 0, 1 },
		Parameter{ "Hueshift R range", 0, 2 },
		Parameter{ "Hueshift G", 0, 1 },
		Parameter{ "Hueshift G range", 0, 2 },
		Parameter{ "Hueshift B", 0, 1 },
		Parameter{ "Hueshift B range", 0, 4 },
		Parameter{ "Enable hueshift CMY", 0, 1, true },
		Parameter{ "Hueshift C", 0, 1 },
		Parameter{ "Hueshift C range", 0, 1 },
		Parameter{ "Hueshift M", 0, 1 },
		Parameter{ "Hueshift M range", 0, 1 },
		Parameter{ "Hueshift Y", 0, 1 },
		Parameter{ "Hueshift Y range", 0, 1 },
	};

	template <std::size_t N>
	struct DrtPreset
	{
		const char* label;
		std::array<float, N> values;
	};
	inline constexpr std::array kLooks{
		DrtPreset<64>{ "Standard", { 1.66f, 0.5f, 0.003f, 0.005f, 0, 0, 1, 4, 0, 0, 0.5f, 2, 0.25f, 0.35f, 0.25f, 0.55f, 1, 0.25f, 0.5f, 0, 0.1f, 0.25f, 0.5f, 0, 1, 0.06f, 0.08f, 0.06f, 1, 0.4f, 0.25f, 0.5f, -0.8f, 0.35f, 0.4f, 1, 0, -2.5f, -1.5f, -1.5f, 0.5f, 0.35f, 1, -0.5f, -1.25f, -1.25f, -0.25f, 1, 1, 0.3f, 1, 0.6f, 0.6f, 0.35f, 1, 0.66f, 1, 1, 0.25f, 1, 0, 1, 0, 1 } },
		DrtPreset<64>{ "Arriba", { 1.05f, 0.5f, 0.1f, 0.01f, 0, 0, 1, 4, 1, 1.5f, 0.2f, 2, 0.25f, 0.35f, 0.25f, 0.55f, 1, 0.25f, 0.45f, 0, 0.1f, 0.25f, 0.25f, 0, 1, 0.06f, 0.08f, 0.06f, 1, 1, 0.4f, 0.5f, -0.8f, 0.66f, 0.6f, 1, 0, -2.5f, -1.5f, -1.5f, 0.5f, 0.35f, 1, 0, -1.7f, -2, -0.5f, 1, 1, 0.3f, 1, 0.6f, 0.8f, 0.35f, 1, 0.66f, 1, 1, 0.15f, 1, 0, 1, 0, 1 } },
		DrtPreset<64>{ "Sylvan", { 1.6f, 0.5f, 0.01f, 0.01f, 0, 0, 1, 4, 1, 0.25f, 0.75f, 2, 0.25f, 0.25f, 0.25f, 0.55f, 1, 0.15f, 0.5f, 0.15f, 0.1f, 0.25f, 0.15f, 0.15f, 1, 0.05f, 0.08f, 0.05f, 1, 0.5f, 0.5f, 0.5f, -0.8f, 0.5f, 0.5f, 1, -1, -2, -2, 0, 0.25f, 0.25f, 1, -1, -0.5f, -0.25f, -0.25f, 1, 1, 0.4f, 1, 0.6f, 1.15f, 0.8f, 1.25f, 0.6f, 1, 1, 0.25f, 0.25f, 0.25f, 0.5f, 0.35f, 0.5f } },
		DrtPreset<64>{ "Colorful", { 1.5f, 0.5f, 0.003f, 0.003f, 0, 0, 1, 4, 1, 0.4f, 0.5f, 2, 0.25f, 0.35f, 0.25f, 0.55f, 1, 0.5f, 1, 0, 0.5f, 0.15f, 0.15f, 0.15f, 1, 0.05f, 0.06f, 0.05f, 1, 0.8f, 0.5f, 0.4f, -0.8f, 0.4f, 0.4f, 1, 0, -1.25f, -1.25f, -0.25f, 0.3f, 0.5f, 1, -0.5f, -1.25f, -1.25f, -0.5f, 1, 1, 0.4f, 1, 0.5f, 0.8f, 0.35f, 1, 0.5f, 1, 1, 0.25f, 1, 0, 1, 0.25f, 1 } },
		DrtPreset<64>{ "Aery", { 1.15f, 0.5f, 0.04f, 0.006f, 0, 0, 0, 0.5f, 1, 0.5f, 2, 1, 0.25f, 0.25f, 0.2f, 0.5f, 1, 0, 0.5f, 0.15f, 0.1f, 0, 0.1f, 0, 1, 0.05f, 0.08f, 0.05f, 1, 0.8f, 0.35f, 0.5f, -0.9f, 0.5f, 0.3f, 1, -3, 0, 0, 1, 0.8f, 0.15f, 1, -1, -1, -1, 0, 1, 0.5f, 0.25f, 1, 0.6f, 1, 0.35f, 2, 0.5f, 1.5f, 1, 0.35f, 1, 0.25f, 1, 0.35f, 0.5f } },
		DrtPreset<64>{ "Dystopic", { 1.6f, 0.5f, 0.01f, 0.008f, 1, 0.25f, 0, 1, 1, 1, 0.75f, 3, 0.25f, 0.2f, 0.25f, 0.55f, 1, 0.15f, 0, 0, 0, 0, 0, 0, 1, 0.05f, 0.08f, 0.05f, 1, 0.25f, 0.25f, 0.8f, -0.8f, 0.6f, 0.25f, 1, -2, -2, -2, 0, 0.35f, 0.35f, 1, 0, -1, -1, -1, 1, 1, 0.25f, 1, 0.7f, 1.33f, 1, 2, 0.75f, 2, 1, 1, 0.5f, 1, 1, 1, 0.765f } },
		DrtPreset<64>{ "Umbra", { 1.8f, 0.5f, 0.001f, 0.015f, 0, 0, 1, 4, 1, 1, 1, 5, 0.25f, 0.35f, 0.25f, 0.55f, 1, 0, 0.5f, 0, 0.15f, 0.25f, 0.25f, 0, 1, 0.05f, 0.06f, 0.05f, 1, 0.4f, 0.35f, 0.66f, -0.6f, 0.45f, 0.45f, 1, -2, -4.5f, -3, -4, 0.35f, 0.3f, 1, 0, -2, -1, -0.5f, 1, 1, 0.35f, 1, 0.66f, 1, 0.5f, 2, 0.85f, 2, 1, 0, 1, 0.25f, 1, 0.66f, 0.66f } },
		DrtPreset<64>{ "Base", { 1.66f, 0.5f, 0.003f, 0.005f, 0, 0, 1, 4, 0, 0, 0.5f, 2, 0.25f, 0.35f, 0.25f, 0.55f, 1, 0.5f, 0.5f, 0.15f, 0.15f, 0.8f, 0.5f, 0, 1, 0.05f, 0.06f, 0.05f, 0, 0, 0.5f, 0.5f, 0, 0.5f, 0.5f, 0, 0, 0, 0, 0, 0.5f, 0.35f, 1, -0.5f, -1.6f, -1.6f, -0.8f, 0, 0, 0.25f, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1 } },
	};

	inline constexpr std::array kTones{
		DrtPreset<11>{ "Low Contrast", { 1.4f, 0.5f, 0.003f, 0.005f, 0, 0, 1, 4, 0, 0, 0.5f } },
		DrtPreset<11>{ "Medium Contrast", { 1.66f, 0.5f, 0.003f, 0.005f, 0, 0, 1, 4, 0, 0, 0.5f } },
		DrtPreset<11>{ "High Contrast", { 1.4f, 0.5f, 0.003f, 0.005f, 0, 0, 1, 4, 1, 1, 0.5f } },
		DrtPreset<11>{ "Arriba Tonescale", { 1.05f, 0.5f, 0.1f, 0.01f, 0, 0, 1, 4, 1, 1.5f, 0.2f } },
		DrtPreset<11>{ "Sylvan Tonescale", { 1.6f, 0.5f, 0.01f, 0.01f, 0, 0, 1, 4, 1, 0.25f, 0.75f } },
		DrtPreset<11>{ "Colorful Tonescale", { 1.5f, 0.5f, 0.003f, 0.003f, 0, 0, 1, 4, 1, 0.4f, 0.5f } },
		DrtPreset<11>{ "Aery Tonescale", { 1.15f, 0.5f, 0.04f, 0.006f, 0, 0, 0, 0.5f, 1, 0.5f, 2 } },
		DrtPreset<11>{ "Dystopic Tonescale", { 1.6f, 0.5f, 0.01f, 0.008f, 1, 0.25f, 0, 1, 1, 1, 0.75f } },
		DrtPreset<11>{ "Umbra Tonescale", { 1.8f, 0.5f, 0.001f, 0.015f, 0, 0, 1, 4, 1, 1, 1 } },
		DrtPreset<11>{ "ACES-1.x", { 1, 0.35f, 0.02f, 0, 1, 0.55f, 0, 2, 1, 1.13f, 1 } },
		DrtPreset<11>{ "ACES-2.0", { 1.15f, 0.5f, 0.04f, 0, 0, 1, 1, 1, 0, 1, 0.6f } },
		DrtPreset<11>{ "Marvelous Tonescape", { 1.5f, 0.5f, 0.003f, 0.01f, 1, 0.25f, 0, 4, 1, 1, 1 } },
		DrtPreset<11>{ "DaGrinchi ToneGroan", { 1.2f, 0.5f, 0.02f, 0, 0, 0, 1, 1, 0, 0, 0.6f } },
	};
}
