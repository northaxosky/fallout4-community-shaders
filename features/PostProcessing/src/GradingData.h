#pragma once
#include "PostProcessingValues.h"

#include <bit>
#include <cstdint>

namespace cs::features::post_processing
{
	using Row = settings::Color4;
	using Matrix = std::array<Row, 3>;
	struct Space
	{
		Matrix toXYZ, fromXYZ;
	};

	// FO4 always starts in linear BT.709. Precompute the Bradford adaptation to D65 from ColorSpace.h.
	inline constexpr Space kSrgb = Space{ Matrix{ Row{ 0.412390800f, 0.357584340f, 0.180480790f }, Row{ 0.212639010f, 0.715168680f, 0.072192320f }, Row{ 0.019330820f, 0.119194780f, 0.950532150f } },
		Matrix{ Row{ 3.240969957f, -1.537383185f, -0.498610762f }, Row{ -0.969243658f, 1.875967511f, 0.041555053f }, Row{ 0.055630078f, -0.203976959f, 1.056971518f } } };
	inline constexpr std::array kSpaces{
		kSrgb, kSrgb,
		Space{ Matrix{ Row{ 0.636958048f, 0.144616904f, 0.168880975f }, Row{ 0.262700212f, 0.677998072f, 0.059301716f }, Row{ 0.000000000f, 0.028072693f, 1.060985060f } },
			Matrix{ Row{ 1.716651189f, -0.355670785f, -0.253366281f }, Row{ -0.666684352f, 1.616481236f, 0.015768546f }, Row{ 0.017639857f, -0.042770613f, 0.942103119f } } },
		Space{ Matrix{ Row{ 0.459251655f, 0.295791787f, 0.195412485f }, Row{ 0.215150513f, 0.709133636f, 0.075715851f }, Row{ 0.000272006f, 0.046939514f, 1.041846231f } },
			Matrix{ Row{ 2.690225908f, -1.094001935f, -0.425082348f }, Row{ -0.820082184f, 1.750480908f, 0.026601954f }, Row{ 0.036245755f, -0.078580837f, 0.958746994f } } },
		Space{ Matrix{ Row{ 1.000000000f, 0.000000000f, 0.000000000f }, Row{ 0.000000000f, 1.000000000f, 0.000000000f }, Row{ 0.000000000f, 0.000000000f, 1.000000000f } },
			Matrix{ Row{ 1.000000000f, 0.000000000f, 0.000000000f }, Row{ 0.000000000f, 1.000000000f, 0.000000000f }, Row{ 0.000000000f, 0.000000000f, 1.000000000f } } },
		Space{ Matrix{ Row{ 0.652237541f, 0.128236139f, 0.169982252f }, Row{ 0.267672183f, 0.674339993f, 0.057987834f }, Row{ -0.005381816f, 0.001369056f, 1.093070506f } },
			Matrix{ Row{ 1.660585335f, -0.315295570f, -0.241509332f }, Row{ -0.659926070f, 1.608391464f, 0.017298594f }, Row{ 0.009002568f, -0.003566871f, 0.913643313f } } }
	};

	inline Matrix Convert(unsigned from, unsigned to) noexcept
	{
		if (from == to)
			return kSpaces[4].toXYZ;
		Matrix result{};
		for (unsigned i = 0; i < 3; ++i)
			for (unsigned j = 0; j < 3; ++j)
				for (unsigned k = 0; k < 3; ++k)
					result[i][j] += kSpaces[to].fromXYZ[i][k] * kSpaces[from].toXYZ[k][j];
		return result;
	}

	struct alignas(16) GradeOutput
	{
		settings::Float3 minimum;
		float inputGamma;
		settings::Float3 maximum;
		int type;
		settings::Float3 cinematic;
		float fade;
		unsigned bypass;
		unsigned autoHDR{};
		float lutStrength{ 1.f };
		unsigned padding{};
		bool operator==(const GradeOutput&) const = default;
	};
	static_assert(sizeof(GradeOutput) == 64 && offsetof(GradeOutput, lutStrength) == 56);

	struct LutLayout
	{
		unsigned width, height, depth, columns;

		static LutLayout Detect(unsigned w, unsigned h) noexcept
		{
			if (w >= 4 && h >= 2) {
				if (w > h && w % h == 0)
					return { h, h, w / h, w / h };
				if (w == h) {
					const auto grid = static_cast<unsigned>(std::lround(std::cbrt(double(w))));
					if (grid >= 2 && grid * grid * grid == w)
						return { grid * grid, grid * grid, grid * grid, grid };
				}
			}
			return {};
		}

		std::size_t PixelOffset(unsigned z, unsigned y, std::size_t pitch, std::size_t stride) const noexcept
		{
			return (z / columns * height + y) * pitch + z % columns * width * stride;
		}
	};

	struct DisplayLut
	{
		Matrix input, output;
		Row dimensions;
		std::uint32_t logMode, supportsHDR, pad[2];
		bool operator==(const DisplayLut&) const = default;
	};
	static_assert(sizeof(DisplayLut) == 128 && offsetof(DisplayLut, logMode) == 112);

	// Matches FO4/PostProcessing/ColorGrading/Apply.hlsli at PS and CS b1.
	struct alignas(16) ColorCB
	{
		Matrix cdl, ldr;
		Row inOutGamma, oklch;
		std::array<Row, 7> mixer;
		Row contrast, pivot, white, shadows, midtones, highlights, bounds;
		settings::Float8 curve;
		Matrix inputToWorking, workingToTonemap, tonemapToOutput, workingToXYZ, xyzToWorking;
		Row workingWhitePoint, shadowsOffset, midtonesOffset, highlightsOffset, cinematic, fade, tint;
		std::uint32_t logType, skipLDR, skipLUT, enableTonemap, enableColorSpaceTransform, enableHDR;
		float hdrPeakNits, hdrPaperWhiteNits;
		std::array<std::uint32_t, 72> openDrt;
		float builtinGradingWeight{ 1.f };
		std::uint32_t displayLutCount{};
		float finishingIdentityWeight{ 1.f };
		std::uint32_t finishingLutCount{};
		std::array<DisplayLut, 4> displayLuts{};
		std::array<Row, 4> finishingLuts{};
		bool operator==(const ColorCB&) const = default;
	};
	static_assert(sizeof(ColorCB) == 1648 && offsetof(ColorCB, curve) == 352 && offsetof(ColorCB, openDrt) == 768);
	static_assert(offsetof(ColorCB, builtinGradingWeight) == 1056 && offsetof(ColorCB, displayLuts) == 1072 && offsetof(ColorCB, finishingLuts) == 1584);

	inline constexpr float kLutWeightEpsilon = 1.e-4f;
	inline constexpr std::size_t kLutCount = 2 * kGradeSlots.size();
	using LutDimensions = std::array<settings::Float3, kLutCount>;

	inline float LutWeight(const Settings& s, std::size_t slot) noexcept
	{
		if (slot < kGradeSlots.size())
			return s.use_gt7 ? s.displayLutWeights[slot] : 0.f;
		const auto index = slot - kGradeSlots.size();
		return s.finishingLutWeights[index] * s.finishingLutStrength[index];
	}

	// Missing files retain the corresponding share of the built-in grade or identity.
	// Compact the SRVs with exactly the same permutation as the shader constants.
	inline std::array<std::size_t, kLutCount> ResolveGradeLuts(ColorCB& data, const Settings& s, const LutDimensions& sizes) noexcept
	{
		std::array<std::size_t, kLutCount> sources;
		sources.fill(kLutCount);
		float display = 0, finishing = 0;
		for (std::size_t i = 0; i < sizes.size(); ++i) {
			const float weight = LutWeight(s, i);
			if (!(weight > kLutWeightEpsilon) || sizes[i][0] <= 0)
				continue;
			const Row dimensions{ sizes[i][0], sizes[i][1], sizes[i][2], weight };
			if (i < kGradeSlots.size()) {
				const auto& slot = kGradeSlots[i];
				const auto index = data.displayLutCount++;
				auto& lut = data.displayLuts[index];
				lut.input = Convert(0, std::min(s.*slot.input, 5u));
				lut.output = Convert(std::min(s.*slot.output, 5u), data.enableHDR ? 2u : 0u);
				lut.dimensions = dimensions;
				lut.logMode = std::min(s.*slot.transfer, 3u);
				lut.supportsHDR = s.*slot.hdr;
				sources[index] = i;
				display += weight;
			} else {
				const auto index = data.finishingLutCount++;
				data.finishingLuts[index] = dimensions;
				sources[index + kGradeSlots.size()] = i;
				finishing += weight;
			}
		}
		if (display > 1.f)
			for (auto& lut : data.displayLuts)
				lut.dimensions[3] /= display;
		if (finishing > 1.f)
			for (auto& lut : data.finishingLuts)
				lut[3] /= finishing;
		data.builtinGradingWeight = 1.f - display > kLutWeightEpsilon ? 1.f - display : 0.f;
		data.finishingIdentityWeight = 1.f - finishing > kLutWeightEpsilon ? 1.f - finishing : 0.f;
		if (data.displayLutCount || data.finishingLutCount)
			data.cinematic[0] = data.cinematic[1] = 0.f;
		return sources;
	}

	inline bool SupportsHDR(CurveId id) noexcept
	{
		return id == CurveId::kLottes || id == CurveId::kUchimura || id >= CurveId::kGT7;
	}

	inline bool ExpandGrade(const Settings& s, const ColorCB& data) noexcept
	{
		if (!s.enableAutoHDR)
			return false;
		for (std::size_t i = 0; i < data.displayLutCount; ++i)
			if (!s.native_hdr || !data.displayLuts[i].supportsHDR)
				return true;
		return data.builtinGradingWeight > 0 && (!s.use_gt7 || (s.enableTonemap && (!s.native_hdr || !SupportsHDR(s.currentTonemapper))));
	}

	inline ColorCB MakeGrade(const Settings& s, float paperWhite = 0, float peak = 0) noexcept
	{
		static const Settings defaults{};
		const auto row = [](const settings::Float3& a) { return Row{ a[0], a[1], a[2], 0 }; };
		ColorCB data{};
		data.cdl = { row(s.slope), row(s.power), row(s.cdlOffset) };
		data.ldr = { s.lift, s.gamma, s.gain };
		data.oklch = row(s.oklchSaturation);
		bool neutral = s.oklchSaturation == defaults.oklchSaturation && s.exposureTemperatureTint == defaults.exposureTemperatureTint &&
		               s.slope == defaults.slope && s.power == defaults.power && s.cdlOffset == defaults.cdlOffset &&
		               s.channel_contrast == defaults.channel_contrast && s.channel_pivot == defaults.channel_pivot &&
		               s.shadowsGain == defaults.shadowsGain && s.midtonesGain == defaults.midtonesGain && s.highlightsGain == defaults.highlightsGain &&
		               s.shadowsOffset == defaults.shadowsOffset && s.midtonesOffset == defaults.midtonesOffset && s.highlightsOffset == defaults.highlightsOffset &&
		               (s.skipLDR || (s.lift == defaults.lift && s.gamma == defaults.gamma && s.gain == defaults.gain));
		for (std::size_t i = 0; i < kMixer.size(); ++i) {
			data.mixer[i] = row(s.*kMixer[i]);
			neutral &= (s.*kMixer[i]) == (defaults.*kMixer[i]);
		}
		data.contrast = row(s.channel_contrast);
		data.pivot = row(s.channel_pivot);
		data.white = row(s.exposureTemperatureTint);
		data.shadows = row(s.shadowsGain);
		data.midtones = row(s.midtonesGain);
		data.highlights = row(s.highlightsGain);
		data.bounds = s.shadowsHighlightsRange;
		data.curve = s.CurveValues();
		data.enableTonemap = s.use_gt7 && s.enableTonemap;
		const unsigned ws = s.processColorSpace;
		const auto curve = s.currentTonemapper;
		const bool hdr = paperWhite > 0 && s.native_hdr && s.use_gt7;
		data.enableHDR = hdr;
		data.hdrPaperWhiteNits = hdr ? std::max(paperWhite, 1.f) : 203.f;
		data.hdrPeakNits = hdr ? std::max(peak, data.hdrPaperWhiteNits) : 1000.f;
		// Upstream TonemapperInfo uses BT.2020 for GT7 and the HDR RenoDX operators except PsychoV.
		const bool wide = curve == CurveId::kOriginalGT7 ||
		                  (hdr && (curve == CurveId::kGT7 || (curve >= CurveId::kNeutwo && curve <= CurveId::kHermite)));
		const unsigned input = !data.enableTonemap ? ws : curve == CurveId::kOpenDRT ? 4u :
		                                              wide                           ? 2u :
		                                                                               0u;
		const unsigned output = !data.enableTonemap ? ws : wide || (hdr && curve == CurveId::kOpenDRT) ? 2u :
		                                                                                                 0u;
		data.inputToWorking = Convert(0, ws);
		data.workingToTonemap = Convert(ws, input);
		data.tonemapToOutput = Convert(output, hdr ? 2u : 0u);
		data.workingToXYZ = kSpaces[ws].toXYZ;
		data.xyzToWorking = kSpaces[ws].fromXYZ;
		data.workingWhitePoint = { 0.3127f, 0.329f, 0, 0 };
		data.shadowsOffset = row(s.shadowsOffset);
		data.midtonesOffset = row(s.midtonesOffset);
		data.highlightsOffset = row(s.highlightsOffset);
		data.cinematic = { !hdr && neutral && s.currentTonemapper == CurveId::kGT7 && data.enableTonemap ? 1.f : 0.f, !hdr && neutral && !data.enableTonemap && (!s.useLog || s.invertLog) ? 1.f : 0.f, 0, static_cast<float>(s.currentTonemapper) };
		data.logType = s.useLog ? ((1u << s.logType) | ((s.invertLog || data.enableTonemap) ? 8u : 0u)) : 0u;
		data.skipLUT = s.skipLUT;
		// Skyrim computes NeutralGrading in VSColorGrading. The fused FO4 draw uses
		// the game vertex shader, so supply the two flags used inside ColorGrading.
		if (s.skipLUT) {
			unsigned flags = 0;
			if (s.slope == defaults.slope && s.power == defaults.power && s.cdlOffset == defaults.cdlOffset)
				flags |= 1u << 2;  // CDL
			if (!data.logType && s.channel_contrast == defaults.channel_contrast &&
				std::ranges::all_of(s.channel_pivot, [](float v) { return v != 0 && std::isfinite(v); }))
				flags |= 1u << 3;  // Contrast
			data.cinematic[2] = static_cast<float>(flags);
		}
		data.skipLDR = s.skipLDR;
		data.enableColorSpaceTransform = 1;
		if (s.currentTonemapper == CurveId::kOpenDRT) {
			for (std::size_t i = 0; i < kDrtParams.size(); ++i) {
				const auto value = (s.*kOpenDrtRows[i / 8])[i % 8];
				data.openDrt[i] = kDrtParams[i].integral ? static_cast<std::uint32_t>(value) : std::bit_cast<std::uint32_t>(value);
			}
		}
		return data;
	}
}
