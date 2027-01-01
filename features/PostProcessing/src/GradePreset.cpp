#include "GradePreset.h"
#include "GradingData.h"
#include "PostProcessingSettings.h"

#include <DirectXTex.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

namespace cs::features::post_processing
{
	namespace
	{
		using Json = nlohmann::json;

		// OpenDRTConfig.hlsli order. The preset splits the same buffer between two objects.
		constexpr std::array kKeys{
			"input_color_space",
			"output_encoding",
			"clamp",
			"tn_su",
			"tn_Lp",
			"tn_gb",
			"pt_hdr",
			"tn_Lg",
			"tn_con",
			"tn_sh",
			"tn_toe",
			"tn_off",
			"tn_hcon_enable",
			"tn_hcon",
			"tn_hcon_pv",
			"tn_hcon_st",
			"tn_lcon_enable",
			"tn_lcon",
			"tn_lcon_w",
			"cwp",
			"cwp_lm",
			"rs_sa",
			"rs_rw",
			"rs_bw",
			"pt_enable",
			"pt_lml",
			"pt_lml_r",
			"pt_lml_g",
			"pt_lml_b",
			"pt_lmh",
			"pt_lmh_r",
			"pt_lmh_b",
			"ptl_enable",
			"ptl_c",
			"ptl_m",
			"ptl_y",
			"ptm_enable",
			"ptm_low",
			"ptm_low_rng",
			"ptm_low_st",
			"ptm_high",
			"ptm_high_rng",
			"ptm_high_st",
			"brl_enable",
			"brl",
			"brl_r",
			"brl_g",
			"brl_b",
			"brl_rng",
			"brl_st",
			"brlp_enable",
			"brlp",
			"brlp_r",
			"brlp_g",
			"brlp_b",
			"hc_enable",
			"hc_r",
			"hc_r_rng",
			"hs_rgb_enable",
			"hs_r",
			"hs_r_rng",
			"hs_g",
			"hs_g_rng",
			"hs_b",
			"hs_b_rng",
			"hs_cmy_enable",
			"hs_c",
			"hs_c_rng",
			"hs_m",
			"hs_m_rng",
			"hs_y",
			"hs_y_rng"
		};
		static_assert(kKeys.size() == kDrtParams.size());

		float Number(const Json& value)
		{
			if (!value.is_number() || !std::isfinite(value.get<float>()))
				throw std::invalid_argument("Invalid preset number");
			return value.get<float>();
		}

		void ReadVector(auto& result, const Json& v)
		{
			// Shared float4s include a padding component for RGB fields.
			if (!v.is_array() || (v.size() != result.size() && !(result.size() == 3 && v.size() == 4)))
				throw std::invalid_argument("Invalid preset vector");
			for (std::size_t i = 0; i < result.size(); ++i)
				result[i] = Number(v.at(i));
		}

		void ReadScalar(Settings& s, auto member, const Json& value)
		{
			const auto range = kSchema.Find(member).accepted;
			const float x = Number(value);
			if constexpr (std::is_integral_v<std::remove_cvref_t<decltype(s.*member)>>) {
				if (!value.is_number_integer())
					throw std::invalid_argument("Invalid preset index");
			}
			if (x < static_cast<float>(range.min) || x > static_cast<float>(range.max))
				throw std::invalid_argument("Preset value outside the supported range");
			value.get_to(s.*member);
		}

		std::filesystem::path RelativeLut(const std::string& name)
		{
			if (name.empty() || name.contains(':') || name.contains('\0'))
				return {};
			const std::filesystem::path file{ std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()) };
			if (file.has_root_path())
				return {};
			for (const auto& part : file)
				if (part == ".." || part.native().ends_with(L' ') || part.native().ends_with(L'.'))
					return {};
			const auto ext = file.extension().wstring();
			if (_wcsicmp(ext.c_str(), L".dds") && _wcsicmp(ext.c_str(), L".png") && _wcsicmp(ext.c_str(), L".bmp"))
				return {};
			return file;
		}

		void ReadLuts(Settings& s, const Json& blend, bool finishing, const GradeLutProbe& probe)
		{
			if (!blend.is_object() || blend.size() != 1 || !blend.at("states").is_array())
				throw std::invalid_argument("Expected LUT scene states");
			struct Entry
			{
				std::string name;
				float weight, strength;
				unsigned input, output, transfer;
				bool hdr;
			};
			std::vector<Entry> entries;
			double total = 0;
			for (const auto& item : blend.at("states")) {
				const auto& value = item.at("value");
				const auto weight = Number(item.at("weight"));
				total += item.at("weight").get<double>();
				if (!value.is_object() || weight < 0 || total > 1.00001)
					throw std::invalid_argument("Invalid LUT scene weight");
				if (!value.value("enabled", false) || weight <= kLutWeightEpsilon)
					continue;
				const float strength = finishing && value.contains("strength") ? std::clamp(Number(value.at("strength")), 0.f, 1.f) : 1.f;
				const auto name = value.value("path", std::string{});
				if (name.empty() || weight * strength <= kLutWeightEpsilon)
					continue;
				if (RelativeLut(name).empty())
					throw std::invalid_argument("Invalid LUT path");
				const auto index = [&](const char* key, int limit) {
					return static_cast<unsigned>(std::clamp(value.value(key, 0), 0, limit));
				};
				entries.push_back({ name, weight, strength, index("inputColorSpace", 5), index("outputColorSpace", 5),
					index("logMode", 3), value.value("supportsHDR", false) });
			}

			// Skyrim ranks successfully loaded volumes. Probe only when discarding slots at import.
			// Smaller blends keep their paths for the ordinary file-change and reload handling.
			if (entries.size() > kGradeSlots.size() && probe)
				std::erase_if(entries, [&](const Entry& e) { return !probe(e.name); });
			if (entries.size() > kGradeSlots.size()) {
				float effective = 0;
				for (const auto& e : entries)
					effective += e.weight * e.strength;
				std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
					return a.weight * a.strength > b.weight * b.strength;
				});
				entries.resize(kGradeSlots.size());
				float kept = 0;
				for (const auto& e : entries)
					kept += e.weight * e.strength;
				for (auto& e : entries) {
					e.weight = e.weight * e.strength * std::min(1.f, effective) / kept;
					e.strength = 1.f;
				}
			}
			for (std::size_t i = 0; i < kGradeSlots.size(); ++i) {
				const auto& slot = kGradeSlots[i];
				const Entry empty{ {}, 0, 1, 0, 0, 0, false };
				const auto& e = i < entries.size() ? entries[i] : empty;
				if (finishing) {
					s.*slot.finishing = e.name;
					s.finishingLutWeights[i] = e.weight;
					s.finishingLutStrength[i] = e.strength;
				} else {
					s.*slot.display = e.name;
					s.displayLutWeights[i] = e.weight;
					s.*slot.input = e.input;
					s.*slot.output = e.output;
					s.*slot.transfer = e.transfer;
					s.*slot.hdr = e.hdr;
				}
			}
		}
		std::array<float, 2> SceneRange(const Json& layer)
		{
			const auto& range = layer.at("Histogram Auto Exposure").at("settings").at("AdaptationRange");
			return { Number(range.at("x")), Number(range.at("y")) };
		}

		void ReadExposure(Settings& s, const Json& base, const Json& inside)
		{
			const auto& histogram = base.at("Histogram Auto Exposure");
			const auto& h = histogram.at("settings");
			histogram.at("enabled").get_to(s.auto_exposure);
			s.camera_exposure = 0;
			s.histogram_strength = 1;
			s.TimeOfDayExposure = false;
			for (auto member : { &Settings::ExposureCompensation, &Settings::AdaptSpeed })
				ReadScalar(s, member, h.at(kSchema.Find(member).key));
			ReadVector(s.AdaptArea, h.at("AdaptArea"));
			ReadVector(s.AdaptationRange, h.at("AdaptationRange"));
			s.InteriorAdaptationRange = SceneRange(inside);

			const auto& local = base.at("Local Exposure");
			local.at("enabled").get_to(s.local_exposure);
			for (auto member : { &Settings::BaseBlend, &Settings::BlurredLuminanceKernelSize, &Settings::DetailStrength,
					 &Settings::Exposure, &Settings::HighlightContrast, &Settings::HighlightThreshold, &Settings::HighlightThresholdStrength,
					 &Settings::MiddleGreyBias, &Settings::ShadowContrast, &Settings::ShadowThreshold, &Settings::ShadowThresholdStrength, &Settings::Strength })
				ReadScalar(s, member, local.at("settings").at(kSchema.Find(member).key));
		}

		void ReadSceneLighting(Settings& s, const Json& base, const Json& inside)
		{
			const auto& h = base.at("Histogram Auto Exposure").at("settings");
			for (auto member : { &Settings::PurkinjeStrength, &Settings::PurkinjeStartEV, &Settings::PurkinjeMaxEV })
				ReadScalar(s, member, h.at(kSchema.Find(member).key));

			const auto& bloom = base.at("COD Bloom");
			bloom.at("enabled").get_to(s.custom_bloom);
			s.bloom_scale = 1;
			for (auto member : { &Settings::Threshold, &Settings::UpsampleRadius, &Settings::BlendFactor })
				ReadScalar(s, member, bloom.at("settings").at(kSchema.Find(member).key));
			ReadVector(s.MipBlendFactor, bloom.at("settings").at("MipBlendFactor"));
			ReadScalar(s, &Settings::InteriorBloomThreshold, inside.at("COD Bloom").at("settings").at("Threshold"));

			const auto& flare = base.at("Lens Flare");
			flare.at("enabled").get_to(s.lens_flare);
			const auto& f = flare.at("settings");
			ReadScalar(s, &Settings::InteriorFlareThreshold, inside.at("Lens Flare").at("settings").at("ThresholdEV"));
			for (auto member : { &Settings::Intensity, &Settings::ThresholdEV, &Settings::ThresholdRange, &Settings::GhostStrength,
					 &Settings::GhostChromaShift, &Settings::HaloStrength, &Settings::HaloRadius, &Settings::HaloWidth,
					 &Settings::HaloCompression, &Settings::HaloChromaShift })
				ReadScalar(s, member, f.at(kSchema.Find(member).key));
			f.at("GLocalMask").get_to(s.GLocalMask);
			ReadScalar(s, &Settings::GhostModeInt, f.at("GhostModeInt"));
			ReadScalar(s, &Settings::FlareKernelScale, f.at("KernelScale"));
			ReadScalar(s, &Settings::FlareFStop, f.at("FStop"));
			ReadScalar(s, &Settings::FlareBlades, f.at("ApertureBlades"));
			ReadScalar(s, &Settings::FlareRotation, f.at("ApertureRotation"));
			ReadScalar(s, &Settings::FlareResolution, f.at("FFTResolution"));
			ReadVector(s.Tint, f.at("Tint"));
			const auto& ghosts = f.at("Ghosts");
			if (!ghosts.is_array() || ghosts.size() != kGhostColors.size())
				throw std::invalid_argument("Expected eight lens flare ghosts");
			s.GhostMask = 0;
			for (std::size_t i = 0; i < kGhostColors.size(); ++i) {
				const auto& ghost = ghosts.at(i);
				ReadVector(s.*kGhostColors[i], ghost.at("Color"));
				s.ghost_scales[i] = Number(ghost.at("Scale"));
				s.ghost_kernels[i] = Number(ghost.at("KernelScale"));
				if (ghost.at("Enabled").get<bool>())
					s.GhostMask |= 1u << i;
			}
			const auto& vignette = base.at("Vignette");
			vignette.at("enabled").get_to(s.vignette);
			ReadScalar(s, &Settings::FocalLength, vignette.at("settings").at("FocalLength"));
			ReadScalar(s, &Settings::Power, vignette.at("settings").at("Power"));
		}

		void ReadGradeLuts(Settings& s, const Json& grading, const GradeLutProbe& probe)
		{
			if (grading.contains("displayTransformLut"))
				ReadLuts(s, grading.at("displayTransformLut"), false, probe);
			if (grading.contains("finishingLut"))
				ReadLuts(s, grading.at("finishingLut"), true, probe);
		}

		// Only Skyrim JSON uses these names. Keep the established FO4 "GT7" choice and numeric IDs intact.
		bool ReadCurve(Settings& s, const Json& g)
		{
			s.tonemapParams = {};
			if (g.value("useOpenDrt", false)) {
				s.currentTonemapper = CurveId::kOpenDRT;
				if (!g.contains("ODRT1") && !g.contains("ODRT2")) {
					const Settings defaults;
					for (auto row : kOpenDrtRows)
						s.*row = defaults.*row;
					return false;
				}
				const auto& first = g.at("ODRT1");
				const auto& second = g.at("ODRT2");
				for (std::size_t i = 0; i < kKeys.size(); ++i) {
					const auto key = kKeys[i];
					const auto value = Number((first.contains(key) ? first : second).at(key));
					if (value != kDrtParams[i].Limit(value))
						throw std::invalid_argument("OpenDRT value outside the supported range");
					(s.*kOpenDrtRows[i / 8])[i % 8] = value;
				}
				return false;
			}

			const auto name = g.value("currentTonemapper", std::string{ "GT7" });
			const auto match = std::ranges::find_if(kCurves, [&](const auto& item) { return item.value < CurveId::kOpenDRT && item.text == name; });
			if (match == kCurves.end()) {
				// ColorGrading::LoadSettings falls back to the upstream GT7 defaults on an unknown name.
				s.currentTonemapper = CurveId::kOriginalGT7;
				return true;
			}
			s.currentTonemapper = match->value == CurveId::kGT7 ? CurveId::kOriginalGT7 : match->value;
			if (g.contains("tonemapParams")) {
				const auto& rows = g.at("tonemapParams");
				if (!rows.is_array() || rows.size() != 2)
					throw std::invalid_argument("Expected two tone curve rows");
				for (std::size_t i = 0; i < rows.size(); ++i) {
					std::array<float, 4> row;
					ReadVector(row, rows.at(i));
					std::copy(row.begin(), row.end(), s.tonemapParams.begin() + i * row.size());
				}
			}
			return false;
		}

		bool ReadGrade(Settings& s, const Json& g, const GradeLutProbe& probe)
		{
			if (!g.is_object())
				throw std::invalid_argument("Missing grade settings");
			const Settings defaults;
			const bool fallback = ReadCurve(s, g);
			s.use_gt7 = true;
			s.native_hdr = true;
			s.exposure_ev = 0;
			s.contrast = s.saturation = 1;
			s.pivot = defaults.pivot;
			for (auto member : { &Settings::useLog, &Settings::invertLog, &Settings::skipLDR, &Settings::skipLUT,
					 &Settings::enableTonemap, &Settings::enableAutoHDR })
				s.*member = g.value(kSchema.Find(member).key, defaults.*member);
			for (auto member : { &Settings::processColorSpace, &Settings::logType }) {
				const auto key = kSchema.Find(member).key;
				s.*member = defaults.*member;
				if (g.contains(key))
					ReadScalar(s, member, g.at(key));
			}
			s.gameTintBlend = 0;
			s.gameFadeBlend = 1;
			if (g.contains("gameTintBlend"))
				ReadScalar(s, &Settings::gameTintBlend, g.at("gameTintBlend"));
			if (g.contains("gameFadeBlend"))
				ReadScalar(s, &Settings::gameFadeBlend, g.at("gameFadeBlend"));
			s.input_gamma = s.output_gamma = 1;
			if (g.contains("inOutGamma")) {
				ReadScalar(s, &Settings::input_gamma, g.at("inOutGamma").at(2));
				ReadScalar(s, &Settings::output_gamma, g.at("inOutGamma").at(3));
			}
			const auto vector = [&](auto member, std::string_view key) {
				s.*member = defaults.*member;
				if (g.contains(key))
					ReadVector(s.*member, g.at(key));
			};
			s.gameCinematicBlend = {};
			if (g.contains("gameCinematicBlend"))
				ReadVector(s.gameCinematicBlend, g.at("gameCinematicBlend"));
			for (auto member : { &Settings::exposureTemperatureTint, &Settings::oklchSaturation, &Settings::slope, &Settings::power,
					 &Settings::cdlOffset, &Settings::shadowsGain, &Settings::shadowsOffset, &Settings::midtonesGain,
					 &Settings::midtonesOffset, &Settings::highlightsGain, &Settings::highlightsOffset })
				vector(member, kSchema.Find(member).key);
			for (auto member : { &Settings::lift, &Settings::gamma, &Settings::gain, &Settings::shadowsHighlightsRange })
				vector(member, kSchema.Find(member).key);
			vector(&Settings::channel_contrast, "contrast");
			vector(&Settings::channel_pivot, "pivot");
			for (std::size_t i = 0; i < kMixer.size(); ++i) {
				s.*kMixer[i] = defaults.*kMixer[i];
				if (g.contains("oklchColorMixer"))
					ReadVector(s.*kMixer[i], g.at("oklchColorMixer").at(i));
			}
			s.displayLutWeights = s.finishingLutWeights = {};
			ReadGradeLuts(s, g, probe);
			return fallback;
		}
	}

	bool ApplyGradeLuts(Settings& settings, std::istream& stream, const GradeLutProbe& probe)
	try {
		const auto document = Json::parse(stream);
		const auto& grading = document.at("Color Grading and Tone Mapping").at("settings");
		if (!grading.contains("displayTransformLut") && !grading.contains("finishingLut"))
			return false;
		auto next = settings;
		ReadGradeLuts(next, grading, probe);
		settings = std::move(next);
		return true;
	} catch (const std::exception&) {
		return false;
	}

	std::filesystem::path ResolveGradeLut(const std::string& name, const std::filesystem::path& root)
	{
		const auto file = RelativeLut(name);
		if (file.empty())
			return {};
		const auto pack = root / "PostProcessing";
		for (const auto& folder : { root / "LUTs", pack / "LUTs", pack }) {
			std::error_code ec;
			const auto candidate = folder / file;
			if (std::filesystem::is_regular_file(candidate, ec))
				return candidate;
		}
		return {};
	}

	DirectX::ScratchImage GradeVolume(DirectX::ScratchImage image)
	{
		const auto check = [](HRESULT hr) {
			if (FAILED(hr))
				throw std::runtime_error("Could not convert LUT. HRESULT " + std::to_string(hr));
		};
		constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		const auto& info = image.GetMetadata();
		const auto linear = DirectX::MakeLinear(info.format);
		if (linear != info.format && !image.OverrideFormat(linear))
			throw std::runtime_error("Cannot read the LUT as linear values.");
		if (info.dimension == DirectX::TEX_DIMENSION_TEXTURE3D) {
			if (!DirectX::IsCompressed(info.format))
				return image;
			DirectX::ScratchImage expanded;
			check(DirectX::Decompress(image.GetImages(), image.GetImageCount(), info, format, expanded));
			return expanded;
		}

		const auto layout = LutLayout::Detect(static_cast<unsigned>(info.width), static_cast<unsigned>(info.height));
		if (info.dimension != DirectX::TEX_DIMENSION_TEXTURE2D || info.arraySize != 1 || !layout.width ||
			layout.width > 2048 || layout.depth > 2048)
			throw std::runtime_error("Expected a horizontal strip, square grid or 3D LUT.");

		const auto* source = image.GetImage(0, 0, 0);
		if (!source)
			throw std::runtime_error("Empty LUT image.");
		DirectX::ScratchImage converted;
		if (source->format != format) {
			if (DirectX::IsCompressed(source->format))
				check(DirectX::Decompress(*source, format, converted));
			else
				check(DirectX::Convert(*source, format, DirectX::TEX_FILTER_DEFAULT, 0, converted));
			source = converted.GetImage(0, 0, 0);
		}

		DirectX::ScratchImage volume;
		check(volume.Initialize3D(format, layout.width, layout.height, layout.depth, 1));
		constexpr std::size_t stride = 4 * sizeof(std::uint16_t);
		for (unsigned z = 0; z < layout.depth; ++z) {
			const auto& slice = *volume.GetImage(0, 0, z);
			for (unsigned y = 0; y < layout.height; ++y) {
				const auto start = layout.PixelOffset(z, y, source->rowPitch, stride);
				std::memcpy(slice.pixels + y * slice.rowPitch, source->pixels + start, layout.width * stride);
			}
		}
		return volume;
	}

	void UseGameImageSpace(Settings& settings)
	{
		// Keep custom bloom, LUT, optics and the stored tone curve available.
		const Settings defaults;
		settings.use_gt7 = false;
		settings.gameCinematicBlend = defaults.gameCinematicBlend;
		settings.gameTintBlend = defaults.gameTintBlend;
		settings.exposure_ev = defaults.exposure_ev;
		settings.ExposureCompensation = defaults.ExposureCompensation;
		settings.auto_exposure = true;
		settings.camera_exposure = 0;
		settings.histogram_strength = defaults.histogram_strength;
		settings.AdaptArea = defaults.AdaptArea;
		settings.TimeOfDayExposure = true;
		settings.skyrim_scenes = false;
		settings.ease_weather = false;
	}

	void UseSkyrimGrade(Settings& settings)
	{
		ReadGrade(settings, Json::object(), {});
	}

	bool ApplySkyrimGrade(Settings& settings, std::istream& stream, const GradeLutProbe& probe, bool* fallback)
	try {
		const auto document = Json::parse(stream);
		const auto& grade = document.at("Color Grading and Tone Mapping");
		if (!grade.value("enabled", true))
			return false;
		auto next = settings;
		const bool unknown = ReadGrade(next, grade.at("settings"), probe);
		Normalize(next);
		settings = std::move(next);
		if (fallback)
			*fallback = unknown;
		return true;
	} catch (const std::exception&) {
		return false;
	}

	bool ApplySkyrimScenePack(Settings& settings, const std::filesystem::path& folder, const GradeLutProbe& probe, bool* fallback)
	try {
		const auto base = Json::parse(std::ifstream(folder / "Baseline" / "PostProcessing.json"));
		const auto& grade = base.at("Color Grading and Tone Mapping");
		if (grade.at("enabled") != true)
			return false;
		auto filename = folder.filename();
		filename += "_PostProcessing.json";
		if (!std::filesystem::is_regular_file(folder / "InteriorOnly" / filename))
			filename = "Default Post Processing_PostProcessing.json";
		const auto inside = Json::parse(std::ifstream(folder / "InteriorOnly" / filename));
		auto next = settings;
		const bool unknown = ReadGrade(next, grade.at("settings"), probe);
		ReadExposure(next, base, inside);
		ReadSceneLighting(next, base, inside);
		for (std::size_t i = 0; i < kScenePeriods.size(); ++i) {
			const auto file = folder / "TimeOfDay" / kScenePeriods[i] / filename;
			next.*kPeriodRanges[i] = SceneRange(Json::parse(std::ifstream(file)));
		}
		next.skyrim_scenes = true;
		next.ease_weather = true;
		Normalize(next);
		settings = std::move(next);
		if (fallback)
			*fallback = unknown;
		return true;
	} catch (const std::exception&) {
		return false;
	}

	bool ApplyGradePreset(Settings& settings, const std::filesystem::path& baseline, const std::filesystem::path& interior,
		const GradeLutProbe& probe, bool* fallback)
	try {
		const auto base = Json::parse(std::ifstream(baseline));
		const auto inside = Json::parse(std::ifstream(interior));
		const auto& grade = base.at("Color Grading and Tone Mapping");
		if (grade.at("enabled") != true)
			return false;

		auto s = settings;
		const bool unknown = ReadGrade(s, grade.at("settings"), probe);
		// This established import leaves the game's fade control with the player.
		s.gameFadeBlend = settings.gameFadeBlend;
		ReadExposure(s, base, inside);
		Normalize(s);
		settings = std::move(s);
		if (fallback)
			*fallback = unknown;
		return true;
	} catch (const Json::exception&) {
		return false;
	} catch (const std::invalid_argument&) {
		return false;
	}
}
