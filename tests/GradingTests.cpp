#include "BokehMask.h"
#include "CompositeTarget.h"
#include "FlareConvolution.h"
#include "GradePreset.h"
#include "GradingData.h"
#include "PhysicalGlare.h"
#include "Render/Annotation.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderPass.h"
#include "ShaderTestCache.h"

#include <bit>
#include <limits>

#include <DirectXPackedVector.h>
#include <DirectXTex.h>
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensPresets.h"

namespace
{
	using Microsoft::WRL::ComPtr;
	using namespace cs::features::post_processing;

	Settings CheckPreset()
	{
		const auto folder = std::filesystem::path(FO4CS_TEST_SHADER_DIR).parent_path().parent_path() /
		                    "extern/community-shaders-shared/features/Post Processing/SKSE/Plugins/CommunityShaders/Presets/Default Post Processing";
		const auto base = folder / "Baseline/PostProcessing.json";
		constexpr auto layer = "Default Post Processing_PostProcessing.json";
		Settings s;
		std::ifstream stream(base);
		Settings only;
		only.Threshold = 2;
		if (!ApplySkyrimGrade(only, stream) || only.currentTonemapper != CurveId::kOpenDRT || only.gameFadeBlend != 0 ||
			only.odrt_1[0] != 1.5f || only.Threshold != 2)
			throw std::runtime_error("Shipped grade import lost OpenDRT precedence, fade or unrelated bloom settings");
		s.gameFadeBlend = 0.25f;
		s.Threshold = 4;
		s.LutPath = "sample.dds";
		s.auto_exposure = s.local_exposure = false;
		s.Strength = 0;
		s.odrt_1.fill(0);
		if (ApplyGradePreset(s, base, base) || s.currentTonemapper != CurveId::kGT7 || s.auto_exposure || s.odrt_1[0] != 0)
			throw std::runtime_error("Invalid interior layer changed settings");
		if (!ApplyGradePreset(s, base, folder / "InteriorOnly" / layer))
			throw std::runtime_error("Could not read Default Post Processing");
		if (s.currentTonemapper != CurveId::kOpenDRT || s.odrt_1[0] != 1.5f || s.odrt_8[6] != 0.25f ||
			s.gameTintBlend != 0 || s.gameCinematicBlend[2] != 0 || !s.UsesLocalExposure() || !s.UsesHistogram() ||
			s.histogram_strength != 1 || s.TimeOfDayExposure || s.AdaptationRange[0] != -3 || s.InteriorAdaptationRange[0] != -4 ||
			s.Strength != 1 || s.gameFadeBlend != 0.25f || s.Threshold != 4 || s.LutPath != "sample.dds")
			throw std::runtime_error("Unexpected settings from Default Post Processing");

		Settings pack;
		pack.LutPath = "keep.dds";
		if (!ApplySkyrimScenePack(pack, folder) || !pack.skyrim_scenes || !pack.ease_weather || pack.TimeOfDayExposure ||
			pack.currentTonemapper != CurveId::kOpenDRT || pack.gameFadeBlend != 0 || pack.LutPath != "keep.dds" ||
			pack.Threshold != 3 || pack.InteriorBloomThreshold != 2 || pack.BlendFactor != .4f || pack.UpsampleRadius != 5 ||
			pack.MipBlendFactor[6] != 1 || !pack.custom_bloom || !pack.lens_flare || pack.GhostModeInt != 1 ||
			pack.GhostMask != 255 || pack.ThresholdEV != 8 || pack.InteriorFlareThreshold != 7 || pack.Intensity != 1 ||
			!pack.vignette || pack.Power != 3 || pack.FocalLength != 1)
			throw std::runtime_error("Incomplete Skyrim scene lighting import");
		constexpr std::array<std::array<float, 2>, 6> limits{ { { 0, 1 }, { -4, -1 }, { -2, 0 }, { -4, -1 }, { 0, 1 }, { -1.5f, .5f } } };
		for (std::size_t i = 0; i < limits.size(); ++i)
			if (pack.*kPeriodRanges[i] != limits[i])
				throw std::runtime_error("Skyrim scene meter range");
		if (ApplySkyrimScenePack(pack, folder / "InteriorOnly") || pack.Threshold != 3 || !pack.skyrim_scenes)
			throw std::runtime_error("Missing scene pack changed the active lighting");
		UseGameImageSpace(pack);
		if (pack.skyrim_scenes || pack.ease_weather || !pack.TimeOfDayExposure)
			throw std::runtime_error("Game image space retained scene overrides");
		std::puts("Shipped Skyrim ranges, interior thresholds, bloom, flares and vignette passed");

		auto game = s;
		game.AdaptArea = { 0, 0 };
		game.exposure_ev = 2.0f;
		game.ExposureCompensation = -1.0f;
		UseGameImageSpace(game);
		if (game.use_gt7 || !game.UsesImageSpaceMeter(false) || game.UsesImageSpaceMeter(true) ||
			game.histogram_strength != Settings{}.histogram_strength || game.AdaptArea != Settings{}.AdaptArea ||
			game.exposure_ev != 0 || game.ExposureCompensation != 0 || game.gameTintBlend != 1 ||
			game.gameCinematicBlend != Settings{}.gameCinematicBlend || game.LutPath != s.LutPath ||
			game.Threshold != s.Threshold || game.gameFadeBlend != s.gameFadeBlend || game.odrt_1 != s.odrt_1)
			throw std::runtime_error("Fallout 4 image space failed to restore game grading or changed unrelated settings");
		return s;
	}

	void CheckExposureSettings()
	{
		Settings settings;
		settings.Strength = 0.0f;
		if (!settings.UsesHistogram() || settings.UsesLocalExposure())
			throw std::runtime_error("Zero local strength should keep histogram metering");

		for (std::size_t axis = 0; axis < settings.AdaptArea.size(); ++axis) {
			const float extent = settings.AdaptArea[axis];
			settings.AdaptArea[axis] = 0.0f;
			Normalize(settings);
			if (settings.UsesHistogram() || !settings.UsesLocalExposure())
				throw std::runtime_error("An empty meter should switch to manual exposure");
			settings.local_exposure = false;
			if (settings.UsesHistogram() || settings.UsesLocalExposure())
				throw std::runtime_error("An empty meter with local exposure off should keep game exposure");
			settings.local_exposure = true;
			settings.AdaptArea[axis] = extent;
			Normalize(settings);
			if (!settings.UsesHistogram() || settings.UsesLocalExposure())
				throw std::runtime_error("Restoring the meter area should resume histogram metering");
		}
	}

	void Check(HRESULT result)
	{
		if (FAILED(result))
			throw std::runtime_error("D3D11 WARP call returned " + std::to_string(result));
	}

	void CheckSkyrimCurves()
	{
		Settings s;
		if (s.currentTonemapper != CurveId::kGT7 || static_cast<unsigned>(CurveId::kGT7) != 10 ||
			static_cast<unsigned>(CurveId::kOriginalGT7) != 17 || MakeGrade(s).cinematic[0] != 1)
			throw std::runtime_error("Existing Fallout 4 GT7 choice changed");
		s.slope = {};
		s.displayLutWeights[0] = 1;
		s.LutPath = "keep.dds";
		s.Threshold = 4;
		UseSkyrimGrade(s);
		if (s.currentTonemapper != CurveId::kOriginalGT7 || s.CurveValues()[2] != 1000 || s.skipLUT ||
			s.gameCinematicBlend != std::array<float, 3>{} || s.gameTintBlend != 0 || s.slope[0] != 1 ||
			s.displayLutWeights[0] != 0 || s.LutPath != "keep.dds" || s.Threshold != 4)
			throw std::runtime_error("Skyrim grading defaults changed another effect or selected calibrated GT7");

		bool fallback = false;
		const auto read = [&](const std::string& body) {
			std::istringstream stream(R"({"Color Grading and Tone Mapping":{"settings":)" + body + "}}");
			return ApplySkyrimGrade(s, stream, {}, &fallback);
		};
		for (const auto& curve : kCurves) {
			if (curve.value >= CurveId::kOpenDRT)
				continue;
			const auto expected = curve.value == CurveId::kGT7 ? CurveId::kOriginalGT7 : curve.value;
			for (bool direct : { false, true }) {
				const std::string json = R"({"currentTonemapper":")" + std::string(curve.text) + R"(","skipLUT":)" + (direct ? "true}" : "false}");
				if (!read(json) || fallback || s.currentTonemapper != expected || s.skipLUT != direct)
					throw std::runtime_error("Skyrim tone curve name or evaluation mode");
				const auto data = MakeGrade(s);
				if (data.cinematic[0] || data.cinematic[3] != static_cast<float>(expected) || data.skipLUT != unsigned(direct))
					throw std::runtime_error("Skyrim import used the Fallout 4 curve shortcut");
			}
		}
		if (!read("{}") || fallback || s.currentTonemapper != CurveId::kOriginalGT7 ||
			!read(R"({"currentTonemapper":"unknown","tonemapParams":[[3,0,0,0],[0,0,0,0]]})") ||
			!fallback || s.currentTonemapper != CurveId::kOriginalGT7 || s.CurveValues()[0] != 1)
			throw std::runtime_error("Missing or unknown Skyrim curve did not select original GT7");
		if (!read(R"({"currentTonemapper":"PsychoV","tonemapParams":[[2,0,0,0],[0,0,0,0]]})") ||
			fallback || s.CurveValues()[0] != 2 || s.CurveValues()[3] != 1)
			throw std::runtime_error("Legacy PsychoV JSON did not migrate");
		if (read(R"({"currentTonemapper":"GT7","tonemapParams":[[1,0]]})") || s.currentTonemapper != CurveId::kPsychoV)
			throw std::runtime_error("Invalid tone curve changed the grade");
		// VSColorGrading skips only the neutral CDL and linear contrast steps.
		UseSkyrimGrade(s);
		s.useLog = false;
		if (MakeGrade(s).cinematic[2] != 0)
			throw std::runtime_error("Cached grading took a direct shortcut");
		s.skipLUT = true;
		if (MakeGrade(s).cinematic[2] != 12)
			throw std::runtime_error("Direct grading missed neutral CDL or contrast");
		s.useLog = true;
		if (MakeGrade(s).cinematic[2] != 4)
			throw std::runtime_error("Log contrast was skipped");
		s.useLog = false;
		s.cdlOffset[1] = .01f;
		if (MakeGrade(s).cinematic[2] != 8)
			throw std::runtime_error("Non-neutral CDL was skipped");
		s.channel_contrast[2] = .9f;
		if (MakeGrade(s).cinematic[2] != 0)
			throw std::runtime_error("Non-neutral contrast was skipped");
		s.channel_contrast[2] = 1;
		s.channel_pivot[1] = 0;
		if (MakeGrade(s).cinematic[2] != 0)
			throw std::runtime_error("Invalid contrast pivot took a direct shortcut");
		std::puts("Skyrim grade defaults and 16 named curves passed in cached and direct modes");
	}

	void CheckGradeLutSettings()
	{
		Settings s;
		s.currentTonemapper = CurveId::kPsychoV;
		s.tonemapParams = { 2, 0, 0, 0 };
		Normalize(s);
		if (s.tonemapParams != std::array<float, 8>{ 2, 1, 1, 1, 1, 1, 1, 1 })
			throw std::runtime_error("PsychoV migration lost exposure or contrast");
		s.tonemapParams = { 1, 3, -2, .001f, 3, 4, 2, 9 };
		Normalize(s);
		if (s.tonemapParams != std::array<float, 8>{ 1, 2, 0, .01f, 2, 2, 1, 2 })
			throw std::runtime_error("PsychoV controls outside the shader's range");

		s.LutPath = "existing.dds";
		std::istringstream preset(R"({
			"Color Grading and Tone Mapping": {"settings": {
				"displayTransformLut": {"states": [
					{"weight": 0.25, "value": {"enabled":true,"path":"day/sky.dds","inputColorSpace":5,"outputColorSpace":2,"logMode":2,"supportsHDR":true}},
					{"weight": 0.25, "value": {"enabled":false,"path":"off.dds"}},
					{"weight": 0.50, "value": {"enabled":true,"path":"night.png"}}
				]},
				"finishingLut": {"states": [
					{"weight": 0.75, "value": {"enabled":true,"path":"film.bmp","strength":0.5}}
				]}
			}}
		})");
		if (!ApplyGradeLuts(s, preset) || s.LutPath != "existing.dds" || s.displayLutPath0 != "day/sky.dds" ||
			s.displayLutPath1 != "night.png" || s.finishingLutPath0 != "film.bmp" || s.currentTonemapper != CurveId::kPsychoV)
			throw std::runtime_error("Unexpected LUT import");
		LutDimensions sizes{};
		sizes[0] = sizes[1] = sizes[4] = { 16, 16, 16 };
		auto data = MakeGrade(s, 203, 1000);
		const auto sources = ResolveGradeLuts(data, s, sizes);
		if (data.displayLutCount != 2 || data.finishingLutCount != 1 || data.builtinGradingWeight != .25f ||
			data.finishingIdentityWeight != .625f || sources[1] != 1 || sources[4] != 4 || !ExpandGrade(s, data) ||
			data.displayLuts[0].input != Convert(0, 5) || data.displayLuts[0].output != Convert(2, 2) || data.displayLuts[0].logMode != 2)
			throw std::runtime_error("Grade LUT space, HDR capability or identity weight");
		sizes[1] = {};
		data = MakeGrade(s, 203, 1000);
		ResolveGradeLuts(data, s, sizes);
		if (ExpandGrade(s, data) || data.builtinGradingWeight != .75f)
			throw std::runtime_error("Missing display LUT did not fall back to native grading");
		sizes[0] = {};
		sizes[1] = { 16, 16, 16 };
		data = MakeGrade(s);
		if (ResolveGradeLuts(data, s, sizes)[0] != 1 || data.displayLutCount != 1 || data.builtinGradingWeight != .5f)
			throw std::runtime_error("LUT slots did not compact after a missing file");
		s.use_gt7 = false;
		data = MakeGrade(s);
		ResolveGradeLuts(data, s, sizes);
		if (data.displayLutCount || !data.finishingLutCount || data.cinematic[1] != 0)
			throw std::runtime_error("Filmic fallback bypassed the finishing LUT");

		for (const char* invalid : { R"({"weight":1.2,"value":{"enabled":true,"path":"x.dds"}})",
				 R"({"weight":-1,"value":{}})", R"({"weight":1,"value":{"enabled":true,"path":"../x.dds"}})",
				 R"({"weight":1,"value":{"enabled":true,"path":"C:/root.bmp"}})", R"({"weight":1,"value":{"enabled":true,"path":"x.txt"}})" }) {
			std::istringstream bad(std::string(R"({"Color Grading and Tone Mapping":{"settings":{"displayTransformLut":{"states":[]},"finishingLut":{"states":[)") +
								   invalid + "]}}}}");
			if (ApplyGradeLuts(s, bad) || s.displayLutPath0 != "day/sky.dds" || s.finishingLutPath0 != "film.bmp")
				throw std::runtime_error("An invalid LUT pack changed the current grade");
		}
		std::istringstream many(R"({"Color Grading and Tone Mapping":{"settings":{"displayTransformLut":{"states":[
			{"weight":0.02,"value":{"enabled":true,"path":"x.dds"}},{"weight":0.08,"value":{"enabled":true,"path":"y.dds"}},
			{"weight":0.1,"value":{"enabled":true,"path":"z.dds"}},{"weight":0.2,"value":{"enabled":true,"path":"a.dds"}},
			{"weight":0.4,"value":{"enabled":true,"path":"b.dds"}}]}}}})");
		if (!ApplyGradeLuts(s, many) || s.displayLutPath0 != "b.dds" || s.displayLutPath3 != "y.dds" ||
			std::abs(s.displayLutWeights[0] - .4f * .8f / .78f) > 1.e-6f || s.finishingLutPath0 != "film.bmp")
			throw std::runtime_error("The four strongest LUTs lost their combined weight");
		many.clear();
		many.seekg(0);
		const auto loadable = [](const std::string& name) { return name != "b.dds"; };
		if (!ApplyGradeLuts(s, many, loadable) || s.displayLutPath0 != "x.dds" || s.displayLutPath3 != "a.dds" ||
			s.displayLutWeights != std::array<float, 4>{ .02f, .08f, .1f, .2f })
			throw std::runtime_error("Missing high-weight volume dropped a valid display LUT");

		std::istringstream finish(R"({"Color Grading and Tone Mapping":{"settings":{"finishingLut":{"states":[
			{"weight":0.02,"value":{"enabled":true,"path":"x.dds"}},{"weight":0.08,"value":{"enabled":true,"path":"y.dds"}},
			{"weight":0.1,"value":{"enabled":true,"path":"z.dds"}},{"weight":0.2,"value":{"enabled":true,"path":"a.dds","strength":0.05}},
			{"weight":0.4,"value":{"enabled":true,"path":"b.dds"}},{"weight":0.1,"value":{"enabled":true,"path":"c.dds","strength":0.5}}]}}}})");
		if (!ApplyGradeLuts(s, finish, loadable) || s.finishingLutPath0 != "z.dds" || s.finishingLutPath3 != "x.dds" ||
			std::abs(s.finishingLutWeights[0] - .1f * .26f / .25f) > 1.e-6f || s.finishingLutStrength[0] != 1)
			throw std::runtime_error("Finishing LUT ranking included a failed volume or ignored strength");
		s.use_gt7 = true;
		s.displayLutWeights.fill(.5f);
		sizes.fill({ 32, 32, 32 });
		data = MakeGrade(s);
		ResolveGradeLuts(data, s, sizes);
		if (data.builtinGradingWeight != 0 || data.displayLuts[3].dimensions[3] != .25f)
			throw std::runtime_error("Excess display contribution was not normalised");
		std::puts("PsychoV migration, LUT scene import, invalid paths, weights, gamut and AutoHDR passed");
	}

	void CheckVolumeLayout()
	{
		for (bool grid : { false, true }) {
			DirectX::ScratchImage image;
			Check(image.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, grid ? 8u : 16u, grid ? 8u : 4u, 1, 1));
			const auto& plane = *image.GetImage(0, 0, 0);
			const unsigned columns = grid ? 2 : 4;
			for (unsigned z = 0; z < 4; ++z)
				for (unsigned y = 0; y < 4; ++y)
					for (unsigned x = 0; x < 4; ++x) {
						auto* p = plane.pixels + ((z / columns) * 4 + y) * plane.rowPitch + ((z % columns) * 4 + x) * 4;
						p[0] = static_cast<std::uint8_t>(x * 85);
						p[1] = static_cast<std::uint8_t>(y * 85);
						p[2] = static_cast<std::uint8_t>(z * 85);
						p[3] = 255;
					}
			const auto volume = GradeVolume(std::move(image));
			const auto& info = volume.GetMetadata();
			if (info.width != 4 || info.height != 4 || info.depth != 4 || info.format != DXGI_FORMAT_R16G16B16A16_FLOAT)
				throw std::runtime_error("Unexpected LUT decomposition");
			for (unsigned z = 0; z < 4; ++z) {
				const auto& slice = *volume.GetImage(0, 0, z);
				for (unsigned y = 0; y < 4; ++y)
					for (unsigned x = 0; x < 4; ++x) {
						const auto* p = reinterpret_cast<const std::uint16_t*>(slice.pixels + y * slice.rowPitch + x * 8);
						const unsigned index[]{ x, y, z };
						for (unsigned i = 0; i < 3; ++i)
							if (std::abs(DirectX::PackedVector::XMConvertHalfToFloat(p[i]) * 3 - float(index[i])) > .002f)
								throw std::runtime_error("LUT grid order or implicit sRGB decode");
					}
			}
		}
		if (LutLayout::Detect(256, 1).width || LutLayout::Detect(17, 9).width || LutLayout::Detect(32, 32).width ||
			LutLayout::Detect(512, 512).depth != 64 || LutLayout::Detect(128, 16).depth != 8)
			throw std::runtime_error("Invalid LUT dimensions accepted");
		std::puts("Horizontal and square LUTs preserved all coordinates and linear values");
	}

	void CheckMasks(ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		BokehMask mask;
		if (mask.Update(context, 0, {}, root) || mask.view)
			throw std::runtime_error("Procedural bokeh loaded a texture");
		for (unsigned shape = 1; shape <= 6; ++shape) {
			if (!mask.Update(context, shape, {}, root) || !mask.view || !(mask.scale > 0 && mask.radius >= 1))
				throw std::runtime_error("Could not create the selected aperture");
			for (const auto& sample : mask.samples)
				if (!(std::abs(sample.x) <= 1 && std::abs(sample.y) <= 1 && sample.z >= 0 && sample.z <= 1 && sample.w >= 0 && sample.w <= 1))
					throw std::runtime_error("Invalid bokeh sample");
		}
		const auto square = mask.samples;
		const auto path = (root / "PostProcessing/DoF/bokehshapes/square.png").u8string();
		const std::string file(path.begin(), path.end());
		if (!mask.Update(context, 7, file, root) || !mask.view || std::memcmp(square.data(), mask.samples.data(), sizeof(square)) ||
			mask.Update(context, 7, file, root))
			throw std::runtime_error("Custom and built-in aperture samples differ or the cache missed");
		bool rejected = false;
		try {
			mask.Update(context, 7, file + ".missing", root);
		} catch (const std::exception&) {
			rejected = true;
		}
		if (!rejected || mask.view || mask.Update(context, 7, file + ".missing", root))
			throw std::runtime_error("Missing aperture retained the previous image or retried every frame");
		if (!mask.Update(context, 7, file, root) || !mask.view || !mask.Update(context, 0, {}, root) || mask.view)
			throw std::runtime_error("Aperture did not recover or switch back to procedural");
	}

	std::vector<unsigned short> CheckFlare(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		constexpr UINT w = 101, h = 67;
		using Pixel = std::array<float, 4>;
		std::vector<Pixel> image(w * h);
		for (UINT y = 30; y <= 36; ++y)
			for (UINT x = 47; x <= 53; ++x)
				image[y * w + x] = { 8, 8, 8, 1 };
		D3D11_TEXTURE2D_DESC desc{ w, h, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
		D3D11_SUBRESOURCE_DATA initial{ image.data(), w * sizeof(Pixel) };
		ComPtr<ID3D11Texture2D> input, output, copy;
		Check(device->CreateTexture2D(&desc, &initial, &input));
		ComPtr<ID3D11ShaderResourceView> view;
		Check(device->CreateShaderResourceView(input.Get(), nullptr, &view));
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
		desc.Usage = D3D11_USAGE_DEFAULT;
		Check(device->CreateTexture2D(&desc, nullptr, &output));
		ComPtr<ID3D11UnorderedAccessView> uav;
		Check(device->CreateUnorderedAccessView(output.Get(), nullptr, &uav));
		desc.BindFlags = 0;
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		Check(device->CreateTexture2D(&desc, nullptr, &copy));
		D3D11_SAMPLER_DESC spec{};
		spec.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		spec.AddressU = spec.AddressV = spec.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		spec.MaxLOD = D3D11_FLOAT32_MAX;
		ComPtr<ID3D11SamplerState> sampler;
		Check(device->CreateSamplerState(&spec, &sampler));
		context->CSSetSamplers(0, 1, sampler.GetAddressOf());

		Settings s;
		s.GhostModeInt = 1;
		s.FlareResolution = 128;
		s.FlareFStop = 2;
		s.FlareBlades = 5;
		s.FlareKernelScale = .12f;
		s.GhostMask = 3;
		s.ghost_scales[0] = s.ghost_scales[1] = 1;
		s.GhostColor0 = { 1, 0, 0, 1 };
		s.GhostColor1 = { 0, 1, 0, 1 };
		s.GhostChromaShift = s.HaloStrength = 0;
		FlareConvolution pipeline(device, s.FlareResolution, root);
		std::vector<unsigned short> samples, pixels(w * h * 3);
		const auto draw = [&](unsigned expected) {
			auto params = FlareParameters::From(s, s.ResolveOptics(1), w * 2, h * 2);
			params.outputWidth = float(w);
			params.outputHeight = float(h);
			const auto groups = pipeline.Draw(context, view.Get(), uav.Get(), params, s.GhostModeInt == 2);
			if (groups != expected)
				throw std::runtime_error("Unexpected aperture group count");
			context->CopyResource(copy.Get(), output.Get());
			D3D11_MAPPED_SUBRESOURCE data{};
			Check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &data));
			std::array<double, 3> sum{};
			for (UINT y = 0; y < h; ++y) {
				const auto* row = reinterpret_cast<const unsigned short*>(static_cast<const char*>(data.pData) + y * data.RowPitch);
				for (UINT x = 0; x < w; ++x)
					for (UINT channel = 0; channel < 3; ++channel) {
						const auto value = row[4 * x + channel];
						pixels[3 * (y * w + x) + channel] = value;
						sum[channel] += DirectX::PackedVector::XMConvertHalfToFloat(value);
					}
			}
			context->Unmap(copy.Get(), 0);
			samples.insert(samples.end(), pixels.begin(), pixels.end());
			std::printf("Flare mode %u, %u kernels, RGB %.6f %.6f %.6f\n", s.GhostModeInt, groups, sum[0], sum[1], sum[2]);
			if (!std::ranges::all_of(sum, [](double v) { return std::isfinite(v); }))
				throw std::runtime_error("Non-finite flare output");
			return sum;
		};
		const auto single = draw(1);
		const auto quality = pixels;
		D3D11_SHADER_RESOURCE_VIEW_DESC preview{};
		pipeline.Convolved()->GetDesc(&preview);
		if (preview.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || preview.Format != DXGI_FORMAT_R32G32_FLOAT)
			throw std::runtime_error("Unexpected flare convolution preview");
		if (single[0] <= 0 || single[0] != single[1] || single[2] != 0)
			throw std::runtime_error("Unexpected flare colour");
		s.GhostModeInt = 2;
		if (draw(1) != single || pixels != quality)
			throw std::runtime_error("Equal flare kernels should produce one identical convolution");
		s.ghost_kernels[1] = 2;
		const auto split = draw(2);
		if (split[0] <= 0 || split[1] <= 0 || split[0] == split[1] || split[2] != 0 || draw(2) != split)
			throw std::runtime_error("Distinct flare kernels did not accumulate consistently");
		s.FollowGameCamera = true;
		s.BokehBladeCount = 5;
		s.FNumber = 2;
		s.FlareFStop = 8;
		if (draw(2) != split)
			throw std::runtime_error("Linked flare did not use the camera aperture");
		s.FNumber = 8;
		if (draw(2) == split)
			throw std::runtime_error("Cached flare aperture was not refreshed");
		s.GhostMask = 2;
		const auto green = draw(1);
		if (green[0] != 0 || green[1] <= 0 || green[2] != 0)
			throw std::runtime_error("Disabled ghost leaked into the next frame");
		s.GhostMask = 0;
		if (draw(1) != std::array<double, 3>{})
			throw std::runtime_error("Flare did not clear the previous result");

		s.GhostMask = 1;
		s.GhostStrength = 0;
		s.HaloStrength = 1;
		s.HaloRadius = .1f;
		s.ghost_kernels = { 2, 1.75f, 1.5f, 1.25f, 1, .75f, .5f, .25f };
		const auto halo = draw(1);
		const auto reference = pixels;
		s.GhostMask = 255;
		if (halo[0] <= 0 || draw(8) != halo)
			throw std::runtime_error("Ultra should apply the halo only once");
		// Adding zero to negative zero can change the sign bit of a black channel.
		unsigned signedZeros = 0;
		for (std::size_t i = 0; i < pixels.size(); ++i) {
			if (pixels[i] == reference[i])
				continue;
			if ((pixels[i] | reference[i]) & 0x7FFF)
				throw std::runtime_error("Extra aperture groups changed a halo sample");
			++signedZeros;
		}
		std::printf("Halo comparison: %zu channels, %u signed zeros, no value changes\n", pixels.size(), signedZeros);
		return samples;
	}

	void CheckGlare(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		PhysicalGlare glare(root, false);
		Settings s;
		s.FFTResolution = 128;
		constexpr UINT width = 87, height = 57;
		std::vector<std::array<float, 4>> image(width * height);
		for (UINT y = 23; y < 34; ++y)
			for (UINT x = 38; x < 49; ++x)
				image[y * width + x] = { 64, 64, 64, 1 };

		D3D11_TEXTURE2D_DESC desc{ width, height, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
		D3D11_SUBRESOURCE_DATA initial{ image.data(), width * sizeof(image[0]) };
		ComPtr<ID3D11Texture2D> input, copy;
		Check(device->CreateTexture2D(&desc, &initial, &input));
		ComPtr<ID3D11ShaderResourceView> view;
		Check(device->CreateShaderResourceView(input.Get(), nullptr, &view));
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.BindFlags = 0;
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		Check(device->CreateTexture2D(&desc, nullptr, &copy));
		const auto draw = [&] {
			static unsigned begins, ends;
			static bool valid;
			begins = ends = 0;
			valid = true;
			cs::render::annotation::SetProfilerCallbacks(
				[](std::string_view name) {
					valid &= name == "PostProcessing::PhysicalGlare" && begins == ends;
					++begins;
					return true;
				},
				[] { ++ends; });
			auto* result = glare.Draw(context, view.Get(), s, s.ResolveOptics(1), width, height, 0.016f);
			cs::render::annotation::SetProfilerCallbacks(nullptr, nullptr);
			if (!valid || begins != ends || begins != unsigned(result != nullptr))
				throw std::runtime_error("Unexpected glare submission timing");
			return result;
		};
		if (draw())
			throw std::runtime_error("Glare enabled by default");

		const auto check = [&](bool expectLight) {
			auto* result = draw();
			if (!result)
				throw std::runtime_error("No glare output");
			ComPtr<ID3D11Resource> resource;
			result->GetResource(&resource);
			context->CopyResource(copy.Get(), resource.Get());
			D3D11_MAPPED_SUBRESOURCE data{};
			Check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &data));
			float centre = 0, outside = 0;
			bool valid = true;
			for (UINT y = 0; y < height; ++y) {
				const auto* row = reinterpret_cast<const unsigned short*>(static_cast<const char*>(data.pData) + y * data.RowPitch);
				for (UINT x = 0; x < width; ++x) {
					for (UINT c = 0; c < 3; ++c) {
						float value = DirectX::PackedVector::XMConvertHalfToFloat(row[4 * x + c]);
						valid &= std::isfinite(value) && value + image[y * width + x][c] >= 0;
						(image[y * width + x][0] > 0 ? centre : outside) += value;
					}
					valid &= row[4 * x + 3] == 0x3c00;
				}
			}
			context->Unmap(copy.Get(), 0);
			std::printf("Glare %u, aperture %u, centre %f, outside %f\n", s.FFTResolution, s.ApertureMode, centre, outside);
			if (!valid || (expectLight ? outside <= 0 : centre != 0 || outside != 0))
				throw std::runtime_error("Unexpected glare redistribution");
			return outside;
		};
		s.physical_glare = true;
		if (draw())
			throw std::runtime_error("Glare ran without shared frame data");
		cs::render::SharedDataCB frame{};
		D3D11_BUFFER_DESC cb{ sizeof(frame), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
		D3D11_SUBRESOURCE_DATA constants{ &frame };
		ComPtr<ID3D11Buffer> shared;
		Check(device->CreateBuffer(&cb, &constants, &shared));
		context->PSSetConstantBuffers(cs::render::kSharedDataSlot, 1, shared.GetAddressOf());
		const auto separate = check(true);
		s.FollowGameCamera = true;
		s.FNumber = 8;
		s.BokehBladeCount = 5;
		const auto linked = check(true);
		s.FollowGameCamera = false;
		s.FStop = 8;
		s.ApertureBlades = 5;
		if (linked == separate || check(true) != linked)
			throw std::runtime_error("Linked glare did not follow the camera aperture");
		s.GlareThresholdEV = 11;
		check(false);
		s.GlareThresholdEV = 8;
		s.ApertureMode = 1;
		s.TearFilmStrength = 0;
		const auto pupil = check(true);
		s.FollowGameCamera = true;
		s.FNumber = 2;
		if (check(true) != pupil)
			throw std::runtime_error("The lens aperture changed the pupil");
		s.FFTResolution = 256;
		check(true);
		check(true);
		s.TearFilmStrength = 0.5f;
		s.GlareIntensity = 0;
		if (draw())
			throw std::runtime_error("A moving pupil alone submitted glare");
	}

	void CheckExternal(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		std::string error;
		const auto blob = cs::shader_test::CompileToBlob(std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "ExternalGrade.hlsl", {}, "cs_5_0", &error, root);
		if (!blob)
			throw std::runtime_error(error);
		ComPtr<ID3D11ComputeShader> shader;
		Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
		context->CSSetShader(shader.Get(), nullptr, 0);
		D3D11_SAMPLER_DESC samplerDesc{ .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR, .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, .ComparisonFunc = D3D11_COMPARISON_NEVER };
		ComPtr<ID3D11SamplerState> sampler;
		Check(device->CreateSamplerState(&samplerDesc, &sampler));
		context->CSSetSamplers(0, 1, sampler.GetAddressOf());
		D3D11_BUFFER_DESC desc{ .ByteWidth = sizeof(GradeOutput), .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
		ComPtr<ID3D11Buffer> buffer;
		Check(device->CreateBuffer(&desc, nullptr, &buffer));
		context->CSSetConstantBuffers(11, 1, buffer.GetAddressOf());
		constexpr auto format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		D3D11_TEXTURE2D_DESC tex{ 1, 1, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS };
		ComPtr<ID3D11Texture2D> result, copy;
		Check(device->CreateTexture2D(&tex, nullptr, &result));
		ComPtr<ID3D11UnorderedAccessView> view;
		Check(device->CreateUnorderedAccessView(result.Get(), nullptr, &view));
		tex.Usage = D3D11_USAGE_STAGING;
		tex.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		tex.BindFlags = 0;
		Check(device->CreateTexture2D(&tex, nullptr, &copy));
		constexpr Row ramp[] = { { 0, 0, 0, 1 }, { 1, 1, 1, 1 } };
		constexpr Row halfRamp[] = { { 0, 0, 0, 1 }, { 0.5f, 0.5f, 0.5f, 1 } };
		constexpr Row strip[] = { { 0, 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 0, 1, 1 }, { 1, 0, 1, 1 }, { 0, 1, 0, 1 }, { 1, 1, 0, 1 }, { 0, 1, 1, 1 }, { 1, 1, 1, 1 } };
		constexpr Row cube[] = { { 0, 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 1, 1, 0, 1 }, { 0, 0, 1, 1 }, { 1, 0, 1, 1 }, { 0, 1, 1, 1 }, { 1, 1, 1, 1 } };
		for (int type = 0; type <= 3; ++type) {
			ComPtr<ID3D11ShaderResourceView> srv;
			if (type == 3) {
				D3D11_TEXTURE3D_DESC volume{ 2, 2, 2, 1, format, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
				const D3D11_SUBRESOURCE_DATA pixels{ cube, 32, 64 };
				ComPtr<ID3D11Texture3D> texture;
				Check(device->CreateTexture3D(&volume, &pixels, &texture));
				Check(device->CreateShaderResourceView(texture.Get(), nullptr, &srv));
			} else {
				D3D11_TEXTURE2D_DESC image{ type == 2 ? 4u : 2u, type == 2 ? 2u : 1u, 1, 1, format, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
				const D3D11_SUBRESOURCE_DATA pixels{ type == 2 ? strip : ramp, image.Width * 16, 0 };
				ComPtr<ID3D11Texture2D> texture;
				Check(device->CreateTexture2D(&image, &pixels, &texture));
				Check(device->CreateShaderResourceView(texture.Get(), nullptr, &srv));
			}
			// Doubling the input range halves each channel on an identity table, including luma mode.
			const auto check = [&](float range, float strength, float expectedScale) {
				const GradeOutput values{ .minimum = {}, .inputGamma = 1, .maximum = { range, range, range }, .type = type, .lutStrength = strength };
				context->UpdateSubresource(buffer.Get(), 0, nullptr, &values, 0, 0);
				context->CSSetShaderResources(cs::render::kExternalLutSlot.first + (type == 3), 1, srv.GetAddressOf());
				context->CSSetUnorderedAccessViews(0, 1, view.GetAddressOf(), nullptr);
				context->Dispatch(1, 1, 1);
				ID3D11UnorderedAccessView* empty = nullptr;
				context->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
				context->CopyResource(copy.Get(), result.Get());
				D3D11_MAPPED_SUBRESOURCE mapped{};
				Check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped));
				const auto rgb = *static_cast<const Row*>(mapped.pData);
				context->Unmap(copy.Get(), 0);
				std::printf("External LUT %d range %.1f strength %.2f RGB %.6f %.6f %.6f expected scale %.3f\n",
					type, range, strength, rgb[0], rgb[1], rgb[2], expectedScale);
				for (unsigned c = 0; c < 3; ++c)
					if (!std::isfinite(rgb[c]) || std::abs(rgb[c] - (c + 1) * 0.25f * expectedScale) > 0.0001f)
						throw std::runtime_error("LUT interpolation mismatch for type " + std::to_string(type));
			};
			check(1, 1, 1);
			// Keep luma at the same sample coordinate. Halving it on a two-texel ramp
			// also rounds the hardware filter weight, which would mask the blend error.
			if (type == 0) {
				D3D11_TEXTURE2D_DESC image{ 2, 1, 1, 1, format, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
				const D3D11_SUBRESOURCE_DATA pixels{ halfRamp, 32, 0 };
				ComPtr<ID3D11Texture2D> texture;
				Check(device->CreateTexture2D(&image, &pixels, &texture));
				Check(device->CreateShaderResourceView(texture.Get(), nullptr, srv.ReleaseAndGetAddressOf()));
			}
			const float range = type == 0 ? 1.f : 2.f;
			check(range, 0, 1);
			check(range, 0.5f, 0.75f);
			check(range, 1, 0.5f);
		}
		std::puts("External LUTs: luma, channels, strip and volume passed at zero, half and full strength");
	}
	// Draw the shipping pixel shader. The second texel carries the Pip-Boy material class.
	void CheckGradeBindings(ID3D11ShaderReflection* reflection, bool pixel)
	{
		const auto binding = [&](const char* name, UINT slot) {
			D3D11_SHADER_INPUT_BIND_DESC input{};
			Check(reflection->GetResourceBindingDescByName(name, &input));
			if (input.BindPoint != slot || input.BindCount != 1)
				throw std::runtime_error(name);
		};
		binding("ColorCB", 1);
		binding(pixel ? "LinearSampler" : "GradingSampler", pixel ? 13 : 0);
		for (unsigned i = 0; i < kGradeSlots.size(); ++i) {
			binding(("TexDisplayLut" + std::to_string(i)).c_str(), cs::render::kDisplayLutSlot.first + i);
			binding(("TexFinishingLut" + std::to_string(i)).c_str(), cs::render::kFinishingLutSlot.first + i);
		}
		auto* constants = reflection->GetConstantBufferByName("ColorCB");
		D3D11_SHADER_BUFFER_DESC cb{};
		Check(constants->GetDesc(&cb));
		if (cb.Size != sizeof(ColorCB))
			throw std::runtime_error("Unexpected grading constant buffer size");
		const auto offset = [&](const char* key, unsigned expected) {
			D3D11_SHADER_VARIABLE_DESC field{};
			Check(constants->GetVariableByName(key)->GetDesc(&field));
			if (field.StartOffset != expected)
				throw std::runtime_error(key);
		};
		offset("builtinGradingWeight", offsetof(ColorCB, builtinGradingWeight));
		offset("displayLuts", offsetof(ColorCB, displayLuts));
		offset("finishingLuts", offsetof(ColorCB, finishingLuts));
	}

	struct GradeFixture
	{
		Settings values;
		LutDimensions sizes{};
		std::array<ComPtr<ID3D11ShaderResourceView>, kLutCount> volumes;
		std::array<ID3D11ShaderResourceView*, kLutCount> views{};
		ComPtr<ID3D11SamplerState> sampler;

		explicit GradeFixture(ID3D11Device* device)
		{
			values.displayLutWeights = { .1f, .2f, .3f, .4f };
			values.finishingLutWeights = values.displayLutWeights;
			values.finishingLutStrength.fill(.25f);
			D3D11_SAMPLER_DESC spec{ .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR, .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, .ComparisonFunc = D3D11_COMPARISON_NEVER };
			Check(device->CreateSamplerState(&spec, &sampler));
			for (std::size_t i = 0; i < volumes.size(); ++i)
				Set(device, i, static_cast<float>(i + 1) * .1f);
		}

		void Set(ID3D11Device* device, std::size_t i, float grey, unsigned edge = 2)
		{
			sizes[i].fill(float(edge));
			std::vector<Row> pixels(edge * edge * edge);
			const float span = float(edge - 1);
			for (unsigned p = 0; p < pixels.size(); ++p) {
				if (grey >= 0)
					pixels[p] = { grey, grey, grey, 1 };
				else
					pixels[p] = { float(p % edge) / span, float(p / edge % edge) / span, float(p / (edge * edge)) / span, 1 };
			}
			D3D11_TEXTURE3D_DESC desc{ edge, edge, edge, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
			const UINT pitch = edge * static_cast<UINT>(sizeof(Row));
			const D3D11_SUBRESOURCE_DATA data{ pixels.data(), pitch, pitch * edge };
			ComPtr<ID3D11Texture3D> texture;
			Check(device->CreateTexture3D(&desc, &data, &texture));
			Check(device->CreateShaderResourceView(texture.Get(), nullptr, volumes[i].ReleaseAndGetAddressOf()));
			views[i] = volumes[i].Get();
		}

		ColorCB Constants(bool hdr = false) const
		{
			auto data = MakeGrade(values, hdr ? 203.f : 0.f, 1000);
			ResolveGradeLuts(data, values, sizes);
			return data;
		}
	};

	void CheckCachedLuts(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Buffer* buffer, ID3D11Texture3D* lut,
		ID3D11UnorderedAccessView* output, ID3D11Texture3D* copy)
	{
		GradeFixture fixture(device);
		context->CSSetSamplers(0, 1, fixture.sampler.GetAddressOf());
		// Run the same shader with a full-precision UAV to separate texture filtering from the FP16 store.
		D3D11_TEXTURE3D_DESC desc{};
		lut->GetDesc(&desc);
		desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		ComPtr<ID3D11Texture3D> full, readback;
		ComPtr<ID3D11UnorderedAccessView> view;
		Check(device->CreateTexture3D(&desc, nullptr, &full));
		Check(device->CreateUnorderedAccessView(full.Get(), nullptr, &view));
		desc.Width = desc.Height = desc.Depth = 1;
		desc.BindFlags = 0;
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		Check(device->CreateTexture3D(&desc, nullptr, &readback));
		const auto dispatch = [&](ID3D11UnorderedAccessView* uav, ID3D11Texture3D* source, ID3D11Texture3D* staging) {
			context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
			context->Dispatch(8, 8, 8);
			ID3D11UnorderedAccessView* empty = nullptr;
			context->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
			const D3D11_BOX pixel{ 28, 28, 28, 29, 29, 29 };
			context->CopySubresourceRegion(staging, 0, 0, 0, 0, source, 0, &pixel);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Check(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped));
			const float grey = source == lut ? DirectX::PackedVector::XMConvertHalfToFloat(*static_cast<const std::uint16_t*>(mapped.pData)) :
			                                   *static_cast<const float*>(mapped.pData);
			context->Unmap(staging, 0);
			return grey;
		};
		constexpr float subdivisions = float(1u << D3D11_SUBTEXEL_FRACTIONAL_BIT_COUNT);
		const auto sample = [&](float expected, bool hdr = false, bool ramp = false) {
			const auto data = fixture.Constants(hdr);
			context->UpdateSubresource(buffer, 0, nullptr, &data, 0, 0);
			context->CSSetConstantBuffers(1, 1, &buffer);
			context->CSSetShaderResources(cs::render::kDisplayLutSlot, kLutCount, fixture.views.data());
			const float filtered = dispatch(view.Get(), full.Get(), readback.Get());
			const float stored = dispatch(output, lut, copy);
			// A centre-to-centre identity ramp spans edge - 1 texels, each with eight fractional bits.
			const float span = (fixture.sizes[0][0] - 1) * subdivisions;
			const float low = ramp ? std::floor(expected * span) / span : expected;
			const float high = ramp ? std::ceil(expected * span) / span : expected;
			std::printf("Cached LUT edge %.0f expected %.8f filtered %.8f stored %.8f\n", fixture.sizes[0][0], expected, filtered, stored);
			if (!std::isfinite(filtered) || filtered < low - 1e-6f || filtered > high + 1e-6f)
				throw std::runtime_error("Cached LUT blend or transfer");
			// These greys are positive and finite. Only the two adjacent half values can bracket the FP32 result.
			using namespace DirectX::PackedVector;
			const auto nearest = XMConvertFloatToHalf(filtered);
			const float rounded = XMConvertHalfToFloat(nearest);
			const auto lower = static_cast<HALF>(nearest - (rounded > filtered));
			const auto upper = static_cast<HALF>(nearest + (rounded < filtered));
			if (stored != XMConvertHalfToFloat(lower) && stored != XMConvertHalfToFloat(upper))
				throw std::runtime_error("Cached LUT FP16 store");
		};

		// Display average 0.3, finishing average 0.7 at quarter strength.
		sample(.4f);
		fixture.values.displayLutWeights = { 1 };
		fixture.values.finishingLutWeights = {};
		fixture.Set(device, 0, -1);
		const float level = .18f * (std::exp2((28.f / 63 - 444.f / 1023) * 14) - std::exp2(-444.f / 1023 * 14));
		// WARP gives 50/256 at this coordinate on the two-entry ramp.
		sample(std::floor(level * subdivisions) / subdivisions);
		fixture.Set(device, 0, -1, 16);
		sample(level, false, true);
		fixture.values.displayLutLog0 = 1;
		const float aces = (std::log2(level) + 9.72f) / 17.52f;
		sample(aces, false, true);
		// A 65-cube gives exact binary texel values and a 1/16384 sampling interval.
		fixture.Set(device, 0, -1, 65);
		sample(aces, false, true);
		fixture.values.displayLutLog0 = 2;
		sample((std::log2(level * 2231.8263f + 64) - 6) / 14 * .9071359f + .0928641f, false, true);
		fixture.values.displayLutLog0 = 3;
		sample((420.f + std::log10((level + .01f) / .19f) * 261.5f) / 1023, false, true);
		fixture.Set(device, 0, 3.f);
		fixture.Set(device, 4, .5f);
		fixture.values.displayLutLog0 = 0;
		fixture.values.displayLutOutput0 = 2;
		fixture.values.displayLutHDR0 = true;
		fixture.values.finishingLutWeights = { 1 };
		fixture.values.finishingLutStrength[0] = 1;
		sample(1.5f, true);
		fixture.views.fill(nullptr);
		context->CSSetShaderResources(cs::render::kDisplayLutSlot, kLutCount, fixture.views.data());
	}

	std::filesystem::path SkyrimShaderRoot()
	{
		constexpr auto key = L"FO4CS_SKYRIM_SHADER_ROOT";
		const DWORD length = GetEnvironmentVariableW(key, nullptr, 0);
		if (!length)
			return {};
		std::wstring directory(length, L'\0');
		if (GetEnvironmentVariableW(key, directory.data(), length) != length - 1)
			throw std::runtime_error("Cannot read FO4CS_SKYRIM_SHADER_ROOT");
		directory.resize(length - 1);
		return std::filesystem::path(directory);
	}

	std::vector<unsigned short> CheckFastFlare(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root, const char* file, bool& analytical)
	{
		using Pixel = std::array<float, 4>;
		constexpr UINT w = 9, h = 7;
		struct Frame
		{
			cs::render::SharedDataCB data{};
			std::array<float, 4> loadedArea{};  // New in the Skyrim reference header.
		} frame;
		const D3D11_BUFFER_DESC frameDesc{ sizeof(frame), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
		ComPtr<ID3D11Buffer> shared;
		Check(device->CreateBuffer(&frameDesc, nullptr, &shared));
		const auto exposure = [&](float scale) {
			frame.data.PreExposure = scale;
			frame.data.RcpPreExposure = 1 / scale;
			frame.data.PreviousPreExposure = scale;
			context->UpdateSubresource(shared.Get(), 0, nullptr, &frame, 0, 0);
			context->CSSetConstantBuffers(cs::render::kSharedDataSlot, 1, shared.GetAddressOf());
		};
		exposure(1);
		const auto compile = [&](const char* entry) {
			std::string error;
			const auto blob = cs::shader_test::CompileToBlob(root / file, {}, "cs_5_0", &error, root, entry);
			if (!blob)
				throw std::runtime_error(error);
			ComPtr<ID3D11ShaderReflection> reflection;
			Check(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf())));
			const auto checkField = [&](const char* name, UINT slot, const char* field, UINT offset, UINT bytes) {
				// The shared b5 fields can have namespace-qualified names in FXC reflection.
				D3D11_SHADER_DESC desc{};
				Check(reflection->GetDesc(&desc));
				for (UINT i = 0; i < desc.BoundResources; ++i) {
					D3D11_SHADER_INPUT_BIND_DESC binding{};
					Check(reflection->GetResourceBindingDesc(i, &binding));
					if (binding.Type != D3D_SIT_CBUFFER || binding.BindPoint != slot || !std::string_view(binding.Name).ends_with(name))
						continue;
					auto* constants = reflection->GetConstantBufferByName(binding.Name);
					D3D11_SHADER_BUFFER_DESC info{};
					Check(constants->GetDesc(&info));
					if (info.Size > bytes)
						throw std::runtime_error(binding.Name);
					for (UINT j = 0; j < info.Variables; ++j) {
						D3D11_SHADER_VARIABLE_DESC variable{};
						Check(constants->GetVariableByIndex(j)->GetDesc(&variable));
						const std::string_view key(variable.Name);
						if (key != field && !key.ends_with(std::string("::") + field))
							continue;
						if (variable.StartOffset != offset || !(variable.uFlags & D3D_SVF_USED))
							throw std::runtime_error(variable.Name);
						std::printf("%s uses b%u %s.%s at %u\n", entry, slot, binding.Name, variable.Name, variable.StartOffset);
						return;
					}
				}
				throw std::runtime_error(std::string("Missing flare field ") + name + "." + field);
			};
			if (std::string_view(entry) == "CSThreshold") {
				checkField("SharedData", cs::render::kSharedDataSlot, "PreExposure", offsetof(cs::render::SharedDataCB, PreExposure), sizeof(frame));
				checkField("LensFlareConstants", 1, "ThresholdLevel", offsetof(FlareParameters, threshold), sizeof(FlareParameters));
				checkField("LensFlareConstants", 1, "ThresholdRange", offsetof(FlareParameters, range), sizeof(FlareParameters));
				checkField("LensFlareConstants", 1, "DisableThreshold", offsetof(FlareParameters, disableThreshold), sizeof(FlareParameters));
			} else {
				checkField("LensFlareConstants", 1, "ActiveGhostMask", offsetof(FlareParameters, enabled), sizeof(FlareParameters));
				checkField("LensFlareConstants", 1, "GhostColors", offsetof(FlareParameters, colors), sizeof(FlareParameters));
			}
			ComPtr<ID3D11ComputeShader> shader;
			Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
			return shader;
		};
		const auto threshold = compile("CSThreshold");
		const auto ghosts = compile("CSGhostHalo");
		ComPtr<ID3D11Texture2D> output, copy;
		D3D11_TEXTURE2D_DESC desc{ w, h, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS };
		Check(device->CreateTexture2D(&desc, nullptr, &output));
		ComPtr<ID3D11UnorderedAccessView> uav;
		Check(device->CreateUnorderedAccessView(output.Get(), nullptr, &uav));
		desc.BindFlags = 0;
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		Check(device->CreateTexture2D(&desc, nullptr, &copy));
		ComPtr<ID3D11Buffer> buffer;
		const D3D11_BUFFER_DESC cb{ sizeof(FlareParameters), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
		Check(device->CreateBuffer(&cb, nullptr, &buffer));
		context->CSSetConstantBuffers(1, 1, buffer.GetAddressOf());
		D3D11_SAMPLER_DESC spec{};
		spec.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		spec.AddressU = spec.AddressV = spec.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		spec.MaxLOD = D3D11_FLOAT32_MAX;
		ComPtr<ID3D11SamplerState> clamp, border;
		Check(device->CreateSamplerState(&spec, &clamp));
		spec.AddressU = spec.AddressV = spec.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
		Check(device->CreateSamplerState(&spec, &border));
		ID3D11SamplerState* samplers[]{ clamp.Get(), border.Get() };
		context->CSSetSamplers(0, 2, samplers);

		Settings s;
		s.ThresholdEV = 3;
		s.ThresholdRange = 1;
		s.HaloStrength = s.GhostChromaShift = 0;
		s.GhostStrength = 1;
		s.ghost_scales.fill(1);
		for (unsigned i = 0; i < kGhostColors.size(); ++i)
			s.*kGhostColors[i] = { (i + 1) / 8.f, (8 - i) / 8.f, .5f, .5f };
		std::vector<unsigned short> samples;
		const auto draw = [&](ID3D11ComputeShader* shader, Pixel colour, Pixel expected, float rampTolerance = 0) {
			const bool prefilter = shader == threshold.Get();
			const UINT width = prefilter ? 2 * w : w;
			const UINT height = prefilter ? 2 * h : h;
			const std::vector<Pixel> image(width * height, colour);
			D3D11_SUBRESOURCE_DATA initial{ image.data(), width * UINT(sizeof(Pixel)) };
			D3D11_TEXTURE2D_DESC inputDesc{ width, height, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
			ComPtr<ID3D11Texture2D> input;
			ComPtr<ID3D11ShaderResourceView> view;
			Check(device->CreateTexture2D(&inputDesc, &initial, &input));
			Check(device->CreateShaderResourceView(input.Get(), nullptr, &view));
			auto params = FlareParameters::From(s, s.ResolveOptics(1), 2 * w, 2 * h);
			if (params.threshold != 1 || params.disableThreshold != !s.FlareThreshold || params.enabled != s.GhostMask ||
				!std::ranges::all_of(params.colors, [](const auto& c) { return c[3] == .5f; }))
				throw std::runtime_error("Flare parameters lost the threshold, active ghost mask or authored opacity");
			params.outputWidth = float(w);
			params.outputHeight = float(h);
			params.inputWidth = float(width);
			params.inputHeight = float(height);
			context->UpdateSubresource(buffer.Get(), 0, nullptr, &params, 0, 0);
			context->CSSetShaderResources(0, 1, view.GetAddressOf());
			context->CSSetUnorderedAccessViews(0, 1, uav.GetAddressOf(), nullptr);
			context->CSSetShader(shader, nullptr, 0);
			context->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
			ID3D11ShaderResourceView* noInput = nullptr;
			ID3D11UnorderedAccessView* noOutput = nullptr;
			context->CSSetShaderResources(0, 1, &noInput);
			context->CSSetUnorderedAccessViews(0, 1, &noOutput, nullptr);
			context->CopyResource(copy.Get(), output.Get());
			D3D11_MAPPED_SUBRESOURCE data{};
			Check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &data));
			const auto start = samples.size();
			for (UINT y = 0; y < h; ++y) {
				const auto* row = reinterpret_cast<const unsigned short*>(static_cast<const char*>(data.pData) + y * data.RowPitch);
				samples.insert(samples.end(), row, row + 4 * w);
			}
			context->Unmap(copy.Get(), 0);
			for (UINT i = 0; i < w * h; ++i)
				for (UINT c = 0; c < 4; ++c) {
					const float value = DirectX::PackedVector::XMConvertHalfToFloat(samples[start + 4 * i + c]);
					const bool known = prefilter || s.GhostMask == 0 || i == w * h / 2 || c == 3;
					// Only the coloured threshold ramp is inexact after the FP16 store.
					const float tolerance = c != 3 ? rampTolerance : 0;
					if (!std::isfinite(value) || (known && std::abs(value - expected[c]) > tolerance)) {
						std::fprintf(stderr, "%s mask %u threshold %u input %.8f pixel %u channel %u expected %.8f, got %.8f\n",
							prefilter ? "CSThreshold" : "CSGhostHalo", s.GhostMask, unsigned(s.FlareThreshold), colour[0], i, c, expected[c], value);
						analytical = false;
						return;
					}
				}
		};

		s.FlareThreshold = false;
		draw(threshold.Get(), { -.25f, -.25f, -.25f, 1 }, { -.25f, -.25f, -.25f, 1 });
		draw(threshold.Get(), { .125f, 0, -.125f, 1 }, { .125f, 0, -.125f, 1 });
		s.FlareThreshold = true;
		draw(threshold.Get(), { .5f, .5f, .5f, 1 }, { 0, 0, 0, 1 });
		draw(threshold.Get(), { 3, 0, 1.5f, 1 }, { 1.4955f, 0, .74775f, 1 }, .001f);
		draw(threshold.Get(), { 8, 8, 8, 1 }, { 8, 8, 8, 1 });
		// Both level and range scale with linear-light storage. FO4 itself uses identity.
		exposure(2);
		draw(threshold.Get(), { 1.5f, 1.5f, 1.5f, 1 }, { 0, 0, 0, 1 });
		draw(threshold.Get(), { 6, 0, 3, 1 }, { 2.991f, 0, 1.4955f, 1 }, .002f);
		exposure(1);
		for (unsigned mask : { 255u, 0u, 1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u }) {
			s.GhostMask = mask;
			Pixel expected{ 0, 0, 0, 1 };
			for (unsigned i = 0; i < kGhostColors.size(); ++i)
				if (mask & (1u << i)) {
					const auto& color = s.*kGhostColors[i];
					for (unsigned c = 0; c < 3; ++c)
						expected[c] += color[c] * color[3];
				}
			draw(ghosts.Get(), { 1, 1, 1, 1 }, expected);
		}
		return samples;
	}

	void CheckGradeCodes(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root, const std::filesystem::path& upstream)
	{
		using namespace cs::shader_test;
		using Pixel = std::array<float, 4>;
		const Passes test{ device, context };
		context->ClearState();
		test.Triangle(root);
		const auto file = std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "GradeCoords.hlsl";
		auto sky = test.Pixel(upstream, file, "main", { { "REFERENCE", "1" } });
		auto local = test.Pixel(root, file);
		constexpr UINT w = 513, h = 33;
		std::vector<Pixel> chart(w * h);
		for (UINT i = 0; i < w * h; ++i) {
			const float u = float(i) / (w * h - 1);
			chart[i] = { std::exp2(-24.f + 39.f * u), .18f * u, 65504.f * u * u * u, 1 };
		}
		chart.front() = { 0, 0, 0, 1 };
		constexpr auto format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		const D3D11_SUBRESOURCE_DATA data{ chart.data(), w * UINT(sizeof(Pixel)) };
		const Surface source(device, w, h, format, 0, &data), target(device, w, h, format, D3D11_BIND_RENDER_TARGET);
		test.Draw(sky.Get(), target, source.srv.Get());
		const auto reference = target.Read<Pixel>(context);
		test.Draw(local.Get(), target, source.srv.Get());
		const auto actual = target.Read<Pixel>(context);
		context->ClearState();
		size_t changed = 0;
		for (size_t i = 0; i < chart.size(); ++i)
			for (int c = 0; c < 3; ++c)
				if (!std::isfinite(actual[i][c]) || reference[i][c] != actual[i][c]) {
					if (changed < 5)
						std::printf("LUT input %zu/%d %.10g, Skyrim %.10g, FO4 %.10g\n", i, c, chart[i][c], reference[i][c], actual[i][c]);
					++changed;
				}
		std::printf("Cached LUT coordinates vs Skyrim: %zu of %zu differ\n", changed, 3 * chart.size());
		std::printf("LUT bounds %.10g %.10g vs %.10g %.10g\n", reference.front()[0], reference.back()[2], actual.front()[0], actual.back()[2]);
		if (changed || actual.front()[0] != .5f / 64 || actual.back()[2] != 63.5f / 64)
			throw std::runtime_error("Log grade coordinates or half-texel endpoints");
	}

	void CheckFlareResolve(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root, const std::filesystem::path& upstream)
	{
		using namespace cs::shader_test;
		using Pixel = std::array<float, 4>;
		using Half = std::array<std::uint16_t, 4>;
		const Passes test{ device, context };
		context->ClearState();
		const Defines ll{ { "ENABLE_LL", "1" } };
		D3D11_SAMPLER_DESC desc{};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		desc.MaxAnisotropy = 1;
		desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		ComPtr<ID3D11SamplerState> clamp, border;
		Verify(device->CreateSamplerState(&desc, &clamp));
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
		Verify(device->CreateSamplerState(&desc, &border));
		struct Images
		{
			std::vector<Half> steps;
			std::vector<Pixel> output;
		};
		const auto run = [&](const std::filesystem::path& path, bool reference) {
			context->ClearState();
			Images images;
			test.Triangle(path);
			const auto file = reference ? "PostProcessing/LensFlare/lensflare.cs.hlsl" : "FO4/PostProcessing/LensFlare/lensflare.cs.hlsl";
			auto threshold = test.Compute(path, file, "CSThreshold", ll);
			auto ghosts = test.Compute(path, file, "CSGhostHalo", ll);
			auto down = test.Compute(path, file, "CSFlareDown", ll);
			auto up = test.Compute(path, file, "CSFlareUp", ll);
			auto resolve = reference ?
			                   test.Pixel(path, "PostProcessing/Composite/composite.ps.hlsl", "PSComposite", { { "ENABLE_LL", "1" }, { "HAS_LENS_FLARE", "1" } }) :
			                   test.Pixel(path, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "Optics.hlsl", "PSOptics", ll);
			ID3D11SamplerState* samplers[]{ clamp.Get(), border.Get() };
			context->CSSetSamplers(0, 2, samplers);
			context->PSSetSamplers(reference ? 0 : cs::render::kLensSamplerSlot.first, 1, samplers);
			if (!reference)
				test.Constants(cs::render::kFO4SharedDataSlot, cs::render::FO4SharedDataCB{});
			for (auto [w, h] : { std::pair{ 96u, 64u }, { 101u, 67u }, { 257u, 9u }, { 9u, 129u }, { 3u, 2u } }) {
				struct
				{
					cs::render::SharedDataCB data{};
					Pixel padding{};
				} frame;
				// The scene need not have the same size as the display.
				const float displayWidth = w == 101 ? 128.f : float(w);
				const float displayHeight = w == 101 ? 80.f : float(h);
				frame.data.BufferDim = { displayWidth, displayHeight, 1.f / displayWidth, 1.f / displayHeight };
				test.Constants(cs::render::kSharedDataSlot, frame);
				constexpr auto raw = DXGI_FORMAT_R32G32B32A32_FLOAT;
				constexpr auto half = DXGI_FORMAT_R16G16B16A16_FLOAT;
				std::vector<Pixel> input(w * h);
				for (UINT y = 0; y < h; ++y)
					for (UINT x = 0; x < w; ++x)
						input[y * w + x] = { x == w / 3 ? 512.f : 0.f, y == 0 ? 16.f : .01f, x + y < w / 2 ? 8.f : 0.f, 1 };
				const D3D11_SUBRESOURCE_DATA init{ input.data(), w * UINT(sizeof(Pixel)) };
				const Surface scene(device, w, h, raw, 0, &init);
				// Test a larger source on a separate output, as in the off-screen camera draw.
				const UINT sourceWidth = w == 257 ? 301 : w;
				input.assign(sourceWidth * h, Pixel{});
				const D3D11_SUBRESOURCE_DATA clear{ input.data(), sourceWidth * UINT(sizeof(Pixel)) };
				const Surface black(device, sourceWidth, h, raw, 0, &clear);
				const Surface target(device, w, h, raw, D3D11_BIND_RENDER_TARGET);
				context->OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
				auto extent = CompositeTarget(context);
				if (w == 101 && !reference) {
					// A rejected camera draw falls back onto the smaller native target.
					const auto offscreen = CompositeTarget(context, { 128, 80 });
					if (offscreen == extent)
						throw std::runtime_error("Camera fixture needs different extents");
					SceneHistory history;
					history.Complete(1, SceneHistory::MeterStep::Reset, { .target = offscreen, .flare = true });
					if (!history.Retarget(CompositeTarget(context)) || history.Retarget(extent) ||
						history.Next(1, true, false, false) != SceneHistory::MeterStep::Reuse)
						throw std::runtime_error("Camera fallback failed to preserve scene history");
					extent = history.inputs.target;
				}
				context->OMSetRenderTargets(0, nullptr, nullptr);
				if (extent != (w | (h << 16)) || CompositeTarget(context, { w, h }) != extent || CompositeTarget(context) != 0)
					throw std::runtime_error("Flare output dimensions");
				const Surface bright(device, w / 2, h / 2, half, D3D11_BIND_UNORDERED_ACCESS);
				const Surface reflections(device, w / 2, h / 2, half, D3D11_BIND_UNORDERED_ACCESS);
				const Surface temp(device, std::max(w / 4, 1u), std::max(h / 4, 1u), half, D3D11_BIND_UNORDERED_ACCESS);
				Settings s;
				s.ThresholdEV = 3;
				s.GhostMask = 0x95;
				auto data = FlareParameters::From(s, s.ResolveOptics(1.f, float(w) / h), w, h);
				const auto pass = [&](ID3D11ComputeShader* shader, const Surface& from, const Surface& to) {
					data.inputWidth = float(from.width);
					data.inputHeight = float(from.height);
					data.outputWidth = float(to.width);
					data.outputHeight = float(to.height);
					test.Constants(1, data);
					test.Dispatch(shader, to, 8, from.srv.Get());
					auto pixels = to.Read<Half>(context);
					images.steps.insert(images.steps.end(), pixels.begin(), pixels.end());
				};
				if (!reference && w == 101) {
					// A bad red or blue sample must not poison the green band or the FFT.
					std::vector<Pixel> field(w * h, { 0, 32, 0, 1 });
					field[w * h / 2] = { std::numeric_limits<float>::infinity(), 32, std::numeric_limits<float>::quiet_NaN(), 1 };
					const D3D11_SUBRESOURCE_DATA bad{ field.data(), w * UINT(sizeof(Pixel)) };
					const Surface damaged(device, w, h, raw, 0, &bad);
					for (unsigned bypass : { 0u, 1u }) {
						data.disableThreshold = bypass;
						data.inputWidth = float(w);
						data.inputHeight = float(h);
						data.outputWidth = float(bright.width);
						data.outputHeight = float(bright.height);
						test.Constants(1, data);
						test.Dispatch(threshold.Get(), bright, 8, damaged.srv.Get());
						for (auto pixel : bright.Read<Half>(context))
							if ((pixel[0] & 0x7fff) || pixel[1] != 0x5000 || (pixel[2] & 0x7fff))
								throw std::runtime_error("Invalid radiance entered the flare filter");
					}
					data.disableThreshold = 0;
				}
				pass(threshold.Get(), scene, bright);
				pass(ghosts.Get(), bright, reflections);
				for (unsigned iteration = 0; iteration <= 4; ++iteration) {
					if (iteration) {
						pass(down.Get(), reflections, temp);
						pass(up.Get(), temp, reflections);
					}
					for (Pixel tint : { Pixel{ 1, 1, 1, 1 }, Pixel{ .125f, .5f, .875f, .625f }, Pixel{} }) {
						std::array<Pixel, 5> params{};
						if (reference)
							params[0] = { float(w), float(h), float(reflections.width), float(reflections.height) };
						else
							params[3][3] = std::bit_cast<float>(extent);
						params[reference ? 1 : 4] = tint;
						test.Constants(3, params);
						auto* view = reflections.srv.Get();
						context->PSSetShaderResources(reference ? 2 : cs::render::kPostSceneSlot.first + 1, 1, &view);
						test.Draw(resolve.Get(), target, black.srv.Get());
						const auto pixels = target.Read<Pixel>(context);
						if (w == 101 && iteration == 2) {
							// A viewport changes interpolated UVs but leaves SV_Position in target coordinates.
							const D3D11_VIEWPORT crop{ 7, 5, 87, 51, 0, 1 };
							const Pixel clearColor{ -1, -1, -1, -1 };
							context->ClearRenderTargetView(target.rtv.Get(), clearColor.data());
							context->RSSetViewports(1, &crop);
							context->PSSetShaderResources(0, 1, black.srv.GetAddressOf());
							context->OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
							context->Draw(3, 0);
							context->OMSetRenderTargets(0, nullptr, nullptr);
							ID3D11ShaderResourceView* empty = nullptr;
							context->PSSetShaderResources(0, 1, &empty);
							const auto subset = target.Read<Pixel>(context);
							for (UINT y = 0; y < h; ++y)
								for (UINT x = 0; x < w; ++x) {
									const bool inside = x >= 7 && x < 94 && y >= 5 && y < 56;
									if (subset[y * w + x] != (inside ? pixels[y * w + x] : clearColor))
										throw std::runtime_error("Cropped flare resolve");
								}
						}
						view = nullptr;
						context->PSSetShaderResources(reference ? 2 : cs::render::kPostSceneSlot.first + 1, 1, &view);
						for (const auto& pixel : pixels)
							for (unsigned c = 0; c < 3; ++c)
								if (!std::isfinite(pixel[c]) || pixel[c] < 0 || (tint[3] == 0 && pixel[c] != 0))
									throw std::runtime_error("Invalid flare resolve or light after disabling flare");
						images.output.insert(images.output.end(), pixels.begin(), pixels.end());
					}
				}
			}
			context->ClearState();
			return images;
		};
		const auto expected = run(upstream, true);
		const auto actual = run(root, false);
		if (expected.steps != actual.steps || actual.output.size() != expected.output.size())
			throw std::runtime_error("Flare threshold, ghost, halo or Kawase intermediates differ");
		double squared = 0, energy = 0;
		float peak = 0;
		size_t changed = 0;
		for (size_t i = 0; i < actual.output.size(); ++i)
			for (unsigned c = 0; c < 3; ++c) {
				const float diff = std::abs(actual.output[i][c] - expected.output[i][c]);
				changed += diff != 0;
				peak = std::max(peak, diff);
				squared += double(diff) * diff;
				energy += expected.output[i][c];
			}
		const auto count = actual.output.size() * 3;
		std::printf("Flare blur vs Skyrim: %zu FP16 channels match. Bicubic tint: %zu of %zu differ, peak %.9g, RMS %.9g, sum %.9g\n",
			actual.steps.size() * 4, changed, count, peak, std::sqrt(squared / count), energy);
		if (changed || !(energy > 0))
			throw std::runtime_error("Flare resolve differs from Skyrim");
	}

	void CheckComposite(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		std::string error;
		const auto vs = cs::shader_test::CompileToBlob(root / "PostProcessing/fullscreen.hlsli", {}, "vs_5_0", &error, root, "FullscreenTriangleVS");
		if (!vs)
			throw std::runtime_error(error);
		ComPtr<ID3D11VertexShader> vertex;
		Check(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex));
		context->VSSetShader(vertex.Get(), nullptr, 0);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		const D3D11_VIEWPORT viewport{ 0, 0, 2, 1, 0, 1 };
		context->RSSetViewports(1, &viewport);
		D3D11_TEXTURE2D_DESC desc{ 2, 1, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		const auto image = [&](float grey, float mask) {
			float input[]{ grey, grey, grey, 0, grey, grey, grey, mask };
			const D3D11_SUBRESOURCE_DATA data{ input, sizeof(input) };
			ComPtr<ID3D11Texture2D> texture;
			ComPtr<ID3D11ShaderResourceView> view;
			Check(device->CreateTexture2D(&desc, &data, &texture));
			Check(device->CreateShaderResourceView(texture.Get(), nullptr, &view));
			return view;
		};
		const auto scene = image(.18f, 0), mask = image(0, 4.f / 255), blank = image(0, 0);
		const auto peak = image(65504.f, 0);
		const auto skyrim = SkyrimShaderRoot();
		ComPtr<ID3D11ShaderResourceView> exposed;
		if (!skyrim.empty())
			exposed = image(.18f * 32.f / (1.2f * 1.4f * 1.4f * 48.f), 0);
		const auto blurred = image(.82f, 1), depth = image(.5f, 0);
		desc.BindFlags = D3D11_BIND_RENDER_TARGET;
		ComPtr<ID3D11Texture2D> target, staging;
		Check(device->CreateTexture2D(&desc, nullptr, &target));
		ComPtr<ID3D11RenderTargetView> rtv;
		Check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv));
		context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.Usage = D3D11_USAGE_STAGING;
		Check(device->CreateTexture2D(&desc, nullptr, &staging));
		D3D11_SAMPLER_DESC sampler{};
		sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
		ComPtr<ID3D11SamplerState> point;
		Check(device->CreateSamplerState(&sampler, &point));
		for (UINT slot = 0; slot < 4; ++slot)
			context->PSSetSamplers(slot, 1, point.GetAddressOf());
		const auto constants = [&](UINT slot, const auto& value) {
			D3D11_BUFFER_DESC buffer{ sizeof(value), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
			const D3D11_SUBRESOURCE_DATA data{ &value };
			ComPtr<ID3D11Buffer> cb;
			Check(device->CreateBuffer(&buffer, &data, &cb));
			context->PSSetConstantBuffers(slot, 1, cb.GetAddressOf());
		};
		std::optional<float> originalGT7;
		if (exposed) {
			const auto file = skyrim / "PostProcessing/ColorGrading/colorgrading.hlsl";
			const std::vector<std::pair<const char*, const char*>> defs{ { "TONEMAP_FUNC", "GT7ToneMapping" } };
			const auto upstreamVS = cs::shader_test::CompileToBlob(file, defs, "vs_5_0", &error, skyrim, "VSColorGrading");
			if (!upstreamVS)
				throw std::runtime_error(error);
			const auto upstreamPS = cs::shader_test::CompileToBlob(file, defs, "ps_5_0", &error, skyrim, "PSColorGrading");
			if (!upstreamPS)
				throw std::runtime_error(error);
			ComPtr<ID3D11VertexShader> vertexGrade;
			ComPtr<ID3D11PixelShader> pixelGrade;
			Check(device->CreateVertexShader(upstreamVS->GetBufferPointer(), upstreamVS->GetBufferSize(), nullptr, &vertexGrade));
			Check(device->CreatePixelShader(upstreamPS->GetBufferPointer(), upstreamPS->GetBufferSize(), nullptr, &pixelGrade));
			Settings grade;
			UseSkyrimGrade(grade);
			grade.skipLUT = true;
			auto data = MakeGrade(grade);
			// Skyrim's draw consumes its own cinematic and gamma lanes. Set them to neutral.
			data.cinematic = data.inOutGamma = { 1, 1, 1, 1 };
			constants(1, data);
			ComPtr<ID3D11Buffer> shared;
			context->PSGetConstantBuffers(1, 1, &shared);
			context->VSSetConstantBuffers(1, 1, shared.GetAddressOf());
			context->VSSetShader(vertexGrade.Get(), nullptr, 0);
			context->PSSetShader(pixelGrade.Get(), nullptr, 0);
			context->PSSetShaderResources(0, 1, exposed.GetAddressOf());
			context->Draw(3, 0);
			context->CopyResource(staging.Get(), target.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			originalGT7 = *static_cast<const float*>(mapped.pData);
			context->Unmap(staging.Get(), 0);
			if (!std::isfinite(*originalGT7) || *originalGT7 <= 0)
				throw std::runtime_error("Invalid Skyrim direct GT7 reference");
			context->VSSetShader(vertex.Get(), nullptr, 0);
		}

		cs::render::FO4SharedDataCB host{};
		host.PostOutput.z = 1;
		host.PostVignette = {};
		constants(cs::render::kFO4SharedDataSlot, host);
		cs::render::SharedDataCB frame{};
		frame.BufferDim = { 2, 1, .5f, 1 };
		frame.HDRData = { 1, 203, 1000, 0 };
		constants(cs::render::kSharedDataSlot, frame);
		using Pixel = std::array<float, 4>;
		constants(2, std::array<Pixel, 6>{ Pixel{}, Pixel{ 1, 1, .18f, .02f }, Pixel{ 1, 0, 1, 1 }, Pixel{}, Pixel{ 1, 1, 1, 1 }, Pixel{ 0, 0, 0, .5f } });
		Settings s;
		s.camera_exposure = 2;
		s.FNumber = 1.4f;
		s.FrameRate = 24;
		s.ShutterAngleDeg = 180;
		s.skipLUT = true;
		GradeFixture fixture(device);
		fixture.values.skipLUT = true;
		const auto direct = fixture.Constants();
		GradeFixture ramp(device);
		ramp.values.skipLUT = true;
		for (std::size_t i = 0; i < kLutCount; ++i)
			ramp.Set(device, i, -1, 2);
		sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
		ComPtr<ID3D11SamplerState> wrong;
		Check(device->CreateSamplerState(&sampler, &wrong));
		context->PSSetSamplers(cs::render::kLinearClampSamplerSlot, 1, fixture.sampler.GetAddressOf());
		context->PSSetShaderResources(cs::render::kDisplayLutSlot, kLutCount, fixture.views.data());
		const auto draw = [&](float iso, bool hdr, bool expand = false, bool volumes = false, bool curve = false) {
			s.ISO = iso;
			const float limit = std::exp2(s.CameraRange(s.FNumber)[0] - 3.f);
			constants(3, std::array<Pixel, 5>{ Pixel{ 1, 1, limit, limit }, Pixel{ 1, 1 }, Pixel{ 0, s.kCameraTarget }, Pixel{ 1 }, Pixel{} });
			constants(1, volumes ? direct : MakeGrade(s, hdr ? 203.f : 0.f, 1000.f));
			constants(11, GradeOutput{ {}, 1, { 1, 1, 1 }, -1, { 1, 1, 1 }, 1, unsigned(!hdr && !volumes && !curve), unsigned(expand) });
			context->Draw(3, 0);
			context->CopyResource(staging.Get(), target.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			const auto* pixels = static_cast<const float*>(mapped.pData);
			const float world = pixels[0], pip = pixels[4];
			context->Unmap(staging.Get(), 0);
			if (!std::isfinite(world) || !std::isfinite(pip) || std::abs(pip - .18f) > 1e-5f)
				throw std::runtime_error("Cinematic output or Pip-Boy mask");
			return world;
		};
		for (std::string_view runtime : { "OG", "NG", "AE" }) {
			ID3D11ShaderResourceView* textures[]{ scene.Get(), blank.Get(), blank.Get(), mask.Get() };
			if (runtime == "OG")
				std::swap(textures[0], textures[1]);
			context->PSSetShaderResources(0, 4, textures);
			float normal = 0;
			for (bool fade : { false, true }) {
				std::vector<std::pair<const char*, const char*>> defs{ { runtime.data(), "1" } };
				if (fade)
					defs.emplace_back("FADE", "1");
				const auto blob = cs::shader_test::CompileToBlob(root / "FO4/PostProcessing/Tonemap.ps.hlsl", defs, "ps_5_0", &error, root);
				if (!blob)
					throw std::runtime_error(error);
				ComPtr<ID3D11PixelShader> shader;
				Check(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
				context->PSSetShader(shader.Get(), nullptr, 0);
				const float low = draw(800, false), high = draw(3200, false), native = draw(3200, true);
				// With full manual metering and a neutral cinematic blend the game's
				// average cannot remove shadow detail, even at the FP16 limit.
				context->PSSetShaderResources(2, 1, peak.GetAddressOf());
				const float isolated = draw(800, false);
				context->PSSetShaderResources(2, 1, blank.GetAddressOf());
				if (low != isolated) {
					std::fprintf(stderr, "Manual exposure changed with game average: %.9g vs %.9g\n", low, isolated);
					throw std::runtime_error("Game adaptation leaked into manual exposure");
				}
				const float expanded = draw(3200, false, true);
				const float mixed = draw(3200, false, false, true);
				// Uniform LUTs hide an inherited point sampler. These volumes have
				// identical dimensions and weights, but vary along all three axes.
				context->PSSetShaderResources(cs::render::kDisplayLutSlot, kLutCount, ramp.views.data());
				context->PSSetSamplers(cs::render::kLinearClampSamplerSlot, 1, wrong.GetAddressOf());
				const float nearest = draw(3200, false, false, true);
				context->PSSetSamplers(cs::render::kLinearClampSamplerSlot, 1, fixture.sampler.GetAddressOf());
				const float filtered = draw(3200, false, false, true);
				if (std::abs(filtered - nearest) < 0.001f || filtered <= 0)
					throw std::runtime_error("Direct LUT ramp did not detect a stale point sampler");
				std::printf("%s fade %d: direct ramp point %.8f linear %.8f\n", runtime.data(), fade, nearest, filtered);
				context->PSSetShaderResources(cs::render::kDisplayLutSlot, kLutCount, fixture.views.data());
				if (originalGT7) {
					const float reference = *originalGT7 * (fade ? .5f : 1.f);
					s.currentTonemapper = CurveId::kOriginalGT7;
					const float value = draw(3200, false, false, false, true);
					s.currentTonemapper = CurveId::kGT7;
					std::printf("%s fade %d: direct GT7 %.9g Skyrim %.9g\n", runtime.data(), fade, value, reference);
					if (std::abs(value - reference) > 1.e-5f)
						throw std::runtime_error("Direct original GT7 or game fade differs from Skyrim");
				}
				std::printf("%s fade %d: direct LUT grey %.6f\n", runtime.data(), fade, mixed);
				if (std::abs(mixed - (fade ? .2f : .4f)) > .0001f)
					throw std::runtime_error("Direct LUT mix or game fade order");
				std::printf("%s fade %d: ISO 800 %.7f, 3200 %.7f, HDR %.7f, AutoHDR %.7f, mask 0.18\n", runtime.data(), fade, low, high, native, expanded);
				const float expected = .18f * 8.f / (1.2f * 1.4f * 1.4f * 48.f) * (fade ? .5f : 1.f);
				if (std::abs(low - expected) > .00001f || std::abs(high - 4 * expected) > .00001f || native <= 0 ||
					(fade && std::abs(native * 2 - normal) > .00001f))
					throw std::runtime_error("Cinematic exposure or double fade");
				// Pumbo expands scene colour relative to paper white before the game fade.
				const float sceneGrey = 4 * expected * (fade ? 2.f : 1.f);
				const float extra = std::pow(sceneGrey, 2.75f) * (1000.f / 203.f - 1.f);
				if (std::abs(expanded - (sceneGrey + extra) * (fade ? .5f : 1.f)) > 1e-5f)
					throw std::runtime_error("AutoHDR luminance or fade order");
				normal = native;
			}
		}
		// Exercise the actual game composites with distinguishable sharp and blurred inputs.
		// Bokeh also requires full-resolution and half-texel-offset pixel coordinates.
		constexpr char source[] = R"(
void main(uint id : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD0,
          out float2 pixel : TEXCOORD1, out float2 shifted : TEXCOORD2)
{
    uv = float2((id << 1) & 2, id & 2);
    pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    pixel = uv * float2(2, 1);
    shifted = pixel - 0.5;
}
)";
		ComPtr<ID3DBlob> coords;
		Check(D3DCompile(source, sizeof(source) - 1, nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &coords, nullptr));
		ComPtr<ID3D11VertexShader> compositeVS;
		Check(device->CreateVertexShader(coords->GetBufferPointer(), coords->GetBufferSize(), nullptr, &compositeVS));
		context->VSSetShader(compositeVS.Get(), nullptr, 0);
		ID3D11ShaderResourceView* inputs[]{ scene.Get(), blurred.Get(), depth.Get() };
		context->PSSetShaderResources(0, 3, inputs);
		ComPtr<ID3D11PixelShader> water[2][2];
		// Leave the ordinary composite constants bound for the waterline check.
		for (bool bokeh : { true, false }) {
			// Both depth conventions give a distance of two, full defocus and a half fog blend.
			const Pixel fog{ .42f, .42f, .42f, 1 }, range{ 4, 0 };
			constants(2, bokeh ?
							 std::array<Pixel, 6>{ Pixel{ 0, 1, 1, 1 }, Pixel{}, Pixel{ 0, 0, 1, 0 }, Pixel{ 2, 1, 1, 10 }, fog, range } :
							 std::array<Pixel, 6>{ Pixel{ 1, 1, 1, 0 }, Pixel{ 1, 1, 1, 0 }, Pixel{ 0, 1, 2, 4 }, Pixel{ 1, 1, 1, 1 }, fog, range });
			for (bool fogged : { false, true }) {
				for (bool skip : { false, true }) {
					std::vector<std::pair<const char*, const char*>> defs{ { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" } };
					if (bokeh)
						defs.emplace_back("COMPOSITE", "1");
					if (fogged)
						defs.emplace_back("FOGGED", "1");
					if (skip)
						defs.emplace_back("FO4_SKIP_DOF", "1");
					const auto blob = cs::shader_test::CompileToBlob(root / (bokeh ? "ISBokehBlur.hlsl" : "ISDepthOfField.hlsl"), defs, "ps_5_0", &error, root);
					if (!blob)
						throw std::runtime_error(error);
					ComPtr<ID3D11PixelShader> shader;
					Check(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
					if (!bokeh)
						water[skip][fogged] = shader;
					context->PSSetShader(shader.Get(), nullptr, 0);
					context->Draw(3, 0);
					context->CopyResource(staging.Get(), target.Get());
					D3D11_MAPPED_SUBRESOURCE mapped{};
					Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
					const float value = static_cast<const float*>(mapped.pData)[4];
					context->Unmap(staging.Get(), 0);
					const float expected = std::lerp(skip ? .18f : .82f, fog[0], fogged ? .5f : 0.f);
					std::printf("DoF bokeh=%d fog=%d bypass=%d observed %.6f expected %.6f\n", bokeh, fogged, skip, value, expected);
					if (!std::isfinite(value) || std::abs(value - expected) > 1e-5f)
						throw std::runtime_error("Incorrect blur selection or fog blend");
				}
			}
		}

		// AE draws the ordinary composite at stencil 255 and the fogged one at 0.
		// Use one pixel on each side so a second full-screen draw cannot hide a bad mask.
		const D3D11_TEXTURE2D_DESC waterDesc{ 2, 1, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL };
		const UINT sides[]{ 0xff000000u, 0 };
		const D3D11_SUBRESOURCE_DATA stencilData{ sides, sizeof(sides) };
		ComPtr<ID3D11Texture2D> stencil;
		ComPtr<ID3D11DepthStencilView> dsv;
		Check(device->CreateTexture2D(&waterDesc, &stencilData, &stencil));
		Check(device->CreateDepthStencilView(stencil.Get(), nullptr, &dsv));
		D3D11_DEPTH_STENCIL_DESC test{};
		test.DepthFunc = D3D11_COMPARISON_ALWAYS;
		test.StencilEnable = TRUE;
		test.StencilReadMask = test.StencilWriteMask = 0xff;
		test.FrontFace = test.BackFace = { D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_REPLACE, D3D11_COMPARISON_EQUAL };
		ComPtr<ID3D11DepthStencilState> equal;
		Check(device->CreateDepthStencilState(&test, &equal));
		context->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());

		for (bool skip : { false, true }) {
			constexpr float clear[4]{};
			context->ClearRenderTargetView(rtv.Get(), clear);
			for (bool fogged : { false, true }) {
				context->OMSetDepthStencilState(equal.Get(), fogged ? 0 : 255);
				context->PSSetShader(water[skip][fogged].Get(), nullptr, 0);
				context->Draw(3, 0);
			}
			context->CopyResource(staging.Get(), target.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			const auto* pixels = static_cast<const float*>(mapped.pData);
			const float above = pixels[0], below = pixels[4];
			context->Unmap(staging.Get(), 0);
			const float expected = skip ? .18f : .82f;
			std::printf("Waterline bypass=%d above %.6f below %.6f\n", skip, above, below);
			if (!std::isfinite(above) || !std::isfinite(below) || std::abs(above - expected) > 1e-5f ||
				std::abs(below - std::lerp(expected, .42f, .5f)) > 1e-5f)
				throw std::runtime_error("Incorrect waterline blur or underwater fog");
		}
		context->ClearState();
	}

	void CheckPostBindings(const std::filesystem::path& root)
	{
		for (const char* runtime : { "OG", "NG", "AE" }) {
			for (bool fade : { false, true }) {
				std::string error;
				std::vector<std::pair<const char*, const char*>> defs{ { runtime, "1" } };
				if (fade)
					defs.emplace_back("FADE", "1");
				const auto blob = cs::shader_test::CompileToBlob(root / "FO4/PostProcessing/Tonemap.ps.hlsl", defs, "ps_5_0", &error, root);
				if (!blob)
					throw std::runtime_error(error);
				ComPtr<ID3D11ShaderReflection> reflection;
				Check(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf())));
				const auto binding = [&](const char* name, UINT slot) {
					D3D11_SHADER_INPUT_BIND_DESC input{};
					Check(reflection->GetResourceBindingDescByName(name, &input));
					if (input.BindPoint != slot || input.BindCount != 1)
						throw std::runtime_error(name);
				};
				CheckGradeBindings(reflection.Get(), true);
				binding("TexPhysicalFlare", 90);
				binding("TexWaveTiles", 91);
				binding("TexWaveKernel", 92);
				binding("TexWaveRegions", 93);
				binding("TexWaveSources", 94);
				binding("TexWaveTail", 95);
				binding("DiffractionParameters", cs::render::kDiffractionConstantsSlot.first);
				binding("PostGradeData", 11);
				D3D11_SHADER_VARIABLE_DESC field{};
				Check(reflection->GetConstantBufferByName("PostGradeData")->GetVariableByName("PostAutoHDR")->GetDesc(&field));
				if (field.StartOffset != offsetof(GradeOutput, autoHDR))
					throw std::runtime_error("AutoHDR offset");
				D3D11_SHADER_BUFFER_DESC wave{};
				Check(reflection->GetConstantBufferByName("DiffractionParameters")->GetDesc(&wave));
				if (wave.Size != 112)
					throw std::runtime_error("Diffraction constant buffer");
			}
		}
		std::puts("Normal and fade bindings verified for OG, NG and AE");
	}

	void CheckSources(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		std::array<ComPtr<ID3D11ComputeShader>, 4> stages;
		const char* entries[]{ "Extract", "PrepareRegions", "ExtractLayers", "SelectSources" };
		for (unsigned i = 0; i < stages.size(); ++i) {
			std::string error;
			const auto blob = cs::shader_test::CompileToBlob(root / "FO4/PostProcessing/PhysicalLensFlare/flare.cs.hlsl", {}, "cs_5_0", &error, root, entries[i]);
			if (!blob)
				throw std::runtime_error(error);
			Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &stages[i]));
		}
		constexpr UINT w = 128, h = 72, tiles = 64 * 36;
		D3D11_TEXTURE2D_DESC desc{ w, h, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		ComPtr<ID3D11Texture2D> scene;
		ComPtr<ID3D11ShaderResourceView> view;
		Check(device->CreateTexture2D(&desc, nullptr, &scene));
		Check(device->CreateShaderResourceView(scene.Get(), nullptr, &view));
		context->CSSetShaderResources(0, 1, view.GetAddressOf());
		const auto output = [&](UINT count, UINT stride, ComPtr<ID3D11Buffer>& data) {
			D3D11_BUFFER_DESC buffer{ count * stride, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, stride };
			Check(device->CreateBuffer(&buffer, nullptr, &data));
			ComPtr<ID3D11UnorderedAccessView> uav;
			Check(device->CreateUnorderedAccessView(data.Get(), nullptr, &uav));
			return uav;
		};
		ComPtr<ID3D11Buffer> candidates, selected, regions, readback, parameters;
		const auto lights = output(tiles * 2, 32, candidates);
		const auto result = output(16, 32, selected);
		const auto labels = output(tiles, 16, regions);
		D3D11_BUFFER_DESC buffer{ 16 * 32, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
		Check(device->CreateBuffer(&buffer, nullptr, &readback));
		PhysicalLensOptics::Parameters lens{};
		lens.width = w;
		lens.height = h;
		lens.maxSources = 2;
		lens.threshold = .5f;
		buffer = { sizeof(lens), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
		Check(device->CreateBuffer(&buffer, nullptr, &parameters));
		context->CSSetConstantBuffers(0, 1, parameters.GetAddressOf());
		const auto probe = [&](int x, float exposure) {
			std::vector<std::array<float, 4>> pixels(w * h);
			if (x >= 0 && x < int(w))
				pixels[12 * w + x] = { 8, 8, 8, 1 };
			pixels[60 * w + 16] = { .25f, .25f, .25f, 1 };
			lens.manualExposure = exposure;
			context->UpdateSubresource(scene.Get(), 0, nullptr, pixels.data(), w * 16, 0);
			context->UpdateSubresource(parameters.Get(), 0, nullptr, &lens, 0, 0);
			ID3D11UnorderedAccessView* uavs[]{ lights.Get(), result.Get(), nullptr, nullptr, labels.Get() };
			context->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
			for (unsigned i = 0; i < stages.size(); ++i) {
				context->CSSetShader(stages[i].Get(), nullptr, 0);
				context->Dispatch(i % 2 ? 1 : 64, i % 2 ? 1 : 36, 1);
			}
			ID3D11UnorderedAccessView* empty[5]{};
			context->CSSetUnorderedAccessViews(0, 5, empty, nullptr);
			context->CopyResource(readback.Get(), selected.Get());
			D3D11_MAPPED_SUBRESOURCE data{};
			Check(context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &data));
			const auto* values = static_cast<const float*>(data.pData);
			const float energy = values[0] * w * h, u = values[4], second = values[8] * w * h;
			context->Unmap(readback.Get(), 0);
			const float expected = x >= 0 && x < int(w) ? std::max(8 - lens.threshold / exposure, 0.f) : 0;
			std::printf("Lens source x=%d, exposure %.4f, energy %.6f, u %.6f\n", x, exposure, energy, u);
			if (!std::isfinite(energy) || std::abs(energy - expected) > .001f || second != 0 ||
				(expected && (!std::isfinite(u) || std::abs(u * w - x - .5f) > .001f)))
				throw std::runtime_error("Incorrect source position, energy or occlusion");
		};
		probe(61, 1);
		probe(127, 1);
		probe(128, 1);
		probe(81, .05f);
		probe(81, .25f);
		probe(-1, 1);
		context->ClearState();
	}

	void CheckFocus(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		std::string error;
		const auto blob = cs::shader_test::CompileToBlob(root / "PostProcessing/PhysicalLensImaging/focus.cs.hlsl", {}, "cs_5_0", &error, root, "UpdateFocus");
		if (!blob)
			throw std::runtime_error(error);
		ComPtr<ID3D11ComputeShader> shader;
		Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
		context->CSSetShader(shader.Get(), nullptr, 0);
		D3D11_TEXTURE2D_DESC desc{ 2, 1, 1, 1, DXGI_FORMAT_R32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		const float depths[]{ 0, 1 };
		const D3D11_SUBRESOURCE_DATA pixels{ depths, sizeof(depths) };
		ComPtr<ID3D11Texture2D> depth, plane, previous, readback;
		Check(device->CreateTexture2D(&desc, &pixels, &depth));
		desc.Width = 1;
		Check(device->CreateTexture2D(&desc, nullptr, &previous));
		desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
		Check(device->CreateTexture2D(&desc, nullptr, &plane));
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.BindFlags = 0;
		Check(device->CreateTexture2D(&desc, nullptr, &readback));
		ComPtr<ID3D11ShaderResourceView> image, last;
		ComPtr<ID3D11UnorderedAccessView> output;
		Check(device->CreateShaderResourceView(depth.Get(), nullptr, &image));
		Check(device->CreateShaderResourceView(previous.Get(), nullptr, &last));
		Check(device->CreateUnorderedAccessView(plane.Get(), nullptr, &output));
		D3D11_SAMPLER_DESC sampler{};
		sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
		ComPtr<ID3D11SamplerState> linear;
		Check(device->CreateSamplerState(&sampler, &linear));
		context->CSSetSamplers(0, 1, linear.GetAddressOf());
		cs::render::SharedDataCB shared{};
		shared.CameraData = { 1400, 70, 1330, 98000 };
		D3D11_BUFFER_DESC buffer{ sizeof(shared), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
		ComPtr<ID3D11Buffer> camera, params;
		Check(device->CreateBuffer(&buffer, nullptr, &camera));
		context->UpdateSubresource(camera.Get(), 0, nullptr, &shared, 0, 0);
		context->CSSetConstantBuffers(cs::render::kSharedDataSlot, 1, camera.GetAddressOf());
		buffer.ByteWidth = 32;
		Check(device->CreateBuffer(&buffer, nullptr, &params));
		context->CSSetConstantBuffers(0, 1, params.GetAddressOf());
		FocusHistory history;
		Settings settings;
		settings.FollowGameCamera = settings.physical_lens = true;
		std::optional<unsigned> completed;
		const auto pull = [&](FocusFrame step, float x, UINT automatic, float expected, float seconds = 1.f / 60) {
			if (step.Skip() != (expected < 0))
				throw std::runtime_error("Unexpected focus skip");
			if (step.Skip())
				return;
			const unsigned frame = step.number;
			const float speed = settings.FocusBlend(seconds);
			const bool reset = step.Reset(completed);
			struct Parameters
			{
				float u, v, manual, speed;
				UINT screen, cut, padding[2];
			} input{ x, .5f, .004f, speed, automatic, reset || speed >= 1.f, {} };
			context->UpdateSubresource(params.Get(), 0, nullptr, &input, 0, 0);
			ID3D11ShaderResourceView* sources[]{ image.Get(), last.Get() };
			context->CSSetShaderResources(0, 2, sources);
			context->CSSetUnorderedAccessViews(0, 1, output.GetAddressOf(), nullptr);
			context->Dispatch(1, 1, 1);
			ID3D11UnorderedAccessView* empty = nullptr;
			context->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
			ID3D11ShaderResourceView* none = nullptr;
			context->CSSetShaderResources(1, 1, &none);
			context->CopyResource(previous.Get(), plane.Get());
			context->CopyResource(readback.Get(), plane.Get());
			D3D11_MAPPED_SUBRESOURCE data{};
			Check(context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &data));
			const float km = *static_cast<const float*>(data.pData);
			context->Unmap(readback.Get(), 0);
			completed = frame;
			history.Complete(frame, km);
			const float distance = settings.LensFocus(history);
			std::printf("Focus %u: %.7f km, lens %.4f m, expected %.4f m\n", frame, km, distance, expected);
			if (!std::isfinite(km) || std::abs(km * 1000 - expected) > .0001f || distance != km * 1000)
				throw std::runtime_error("Lens and DoF focus mismatch");
		};
		constexpr float closeM = 70 * .01428f, distantM = 1400 * .01428f;
		pull({ 1 }, .25f, 1, closeM);
		pull({ 2 }, .75f, 1, 735 * .01428f);
		if (!FocusFrame{ 2 }.Reuse(completed) || FocusFrame{ .number = 2, .resized = true }.Reuse(completed) ||
			FocusFrame{ .number = 2, .menuChanged = true }.Reuse(completed) || FocusFrame{ 3 }.Reuse(completed))
			throw std::runtime_error("Stale or repeated focus update");
		pull({ .number = 3, .cut = true }, .75f, 1, distantM);
		pull({ .number = 4, .resized = true }, .75f, 0, 4);
		pull({ .number = 5, .depth = false }, .25f, 1, -1);
		pull({ 6 }, .25f, 1, closeM);
		pull({ .number = 7, .shared = false }, .75f, 1, -1);
		pull({ 8 }, .75f, 1, distantM);
		pull({ .number = 9, .menuChanged = true }, .75f, 0, 4);
		const float perFrame = (4.f + distantM) * .5f;
		pull({ 10 }, .75f, 1, perFrame, 1.f / 30);
		settings.focus_real_time = true;
		const float elapsed = perFrame * .25f + closeM * .75f;
		pull({ 11 }, .25f, 1, elapsed, 1.f / 30);
		pull({ 12 }, .75f, 1, elapsed, 0);
		pull({ 14 }, .75f, 1, distantM, 0);
		settings.focus_real_time = false;
		pull({ 15 }, .25f, 1, 735 * .01428f, 1.f / 120);
		context->ClearState();
	}

	// Compare with the active piece of the curve in double precision. The
	// reference must not evaluate the exponential below the shoulder.
	void CheckUchimura(ID3D11Device* device, ID3D11DeviceContext* context, const std::filesystem::path& root)
	{
		using cs::shader_test::Surface;
		using Pixel = std::array<float, 4>;
		const cs::shader_test::Passes passes{ device, context };
		const auto shader = passes.Pixel(root, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "Tonemap.hlsl");
		passes.Triangle(root);
		constexpr UINT count = 260;
		Surface result(device, count, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
		for (auto [start, length] : { std::pair{ .22f, .4f }, { .98f, .5f }, { .99f, .5f }, { .22f, .99f }, { .999f, .99f } }) {
			for (const bool hdr : { false, true }) {
				Settings s;
				s.currentTonemapper = CurveId::kUchimura;
				s.tonemapParams = { 1, 1, 1, start, length, 1.33f, 0, 0 };
				Normalize(s);
				const auto data = MakeGrade(s, hdr ? 203.f : 0.f, 1000.f);
				passes.Constants(1, data);
				const double peak = hdr ? 1000. / 203. : 1.;
				const double cut = start + (peak - start) * length;
				const auto reference = [&](double x) {
					if (x >= cut)
						return peak - (peak - cut) * std::exp((cut - x) / (peak - cut));
					if (x >= start)
						return x;
					const double t = x / start;
					return std::lerp(start * std::pow(t, 1.33), x, t * t * (3 - 2 * t));
				};
				std::array<Pixel, count> inputs{};
				for (UINT i = 0; i <= 256; ++i)
					inputs[i].fill(float(i * peak * 2. / 256.));
				inputs[257] = { .18f, .5f, .9f, 1 };
				inputs[258] = { float(cut - .0001), float(cut), float(cut + .0001), 1 };
				inputs[259] = { start - .0001f, start, start + .0001f, 1 };
				const D3D11_SUBRESOURCE_DATA pixels{ inputs.data(), sizeof(inputs) };
				const Surface source(device, count, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &pixels);
				passes.Draw(shader.Get(), result, source.srv.Get());
				const auto actual = result.Read<Pixel>(context);
				std::printf("Uchimura %s start %.3f length %.3f, output %.6f %.6f %.6f\n", hdr ? "HDR" : "SDR", start, length, actual[257][0], actual[257][1], actual[257][2]);
				for (UINT i = 0; i < count; ++i) {
					for (int channel = 0; channel < 3; ++channel) {
						const double value = actual[i][channel];
						if (!(std::abs(value - reference(inputs[i][channel])) < 4e-6 * peak))
							throw std::runtime_error("Uchimura reference mismatch at " + std::to_string(inputs[i][channel]));
						if (i && i <= 256 && value < actual[i - 1][channel])
							throw std::runtime_error("Uchimura ramp reversed");
					}
				}
			}
		}
		context->ClearState();
	}

	// Point FO4CS_SKYRIM_SHADER_ROOT at a separate upstream Shaders tree containing Common and PostProcessing.
	// Run the original CSLUTGen specialisations with the same constants and target as FO4's dynamic curve selector.
	void CompareSkyrimGrades(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11ComputeShader* port,
		ID3D11Buffer* buffer, ID3D11Texture3D* lut, ID3D11UnorderedAccessView* output, ID3D11Texture3D* copy)
	{
		const auto root = SkyrimShaderRoot();
		if (root.empty())
			return;
		const auto source = root / "PostProcessing/ColorGrading/colorgrading.hlsl";
		constexpr std::array functions{
			"Reinhard",
			"ReinhardExt",
			"HejlBurgessDawsonFilmic",
			"AldridgeFilmic",
			"LottesFilmic",
			"DayFilmic",
			"UchimuraFilmic",
			"AgxMinimal",
			"MelonTonemap",
			"KajiyaTonemap",
			"GT7ToneMapping",
			"PsychoVTonemap",
			"NeutwoTonemap",
			"ACESTonemap",
			"FrostbiteTonemap",
			"HermiteSplineTonemap",
			"OpenDRTTransform",
		};
		static_assert(functions.size() == static_cast<unsigned>(CurveId::kOriginalGT7));
		constexpr unsigned edge = 64;
		using Cube = std::vector<std::array<std::uint16_t, 4>>;
		Cube original(edge * edge * edge), actual(original.size());
		GradeFixture volumes(device);
		for (std::size_t i = 0; i < 4; ++i)
			volumes.Set(device, i, -1, 17);
		const auto run = [&](ID3D11ComputeShader* shader, Settings settings, bool hdr, Cube& cube, bool blend) {
			Normalize(settings);
			auto data = MakeGrade(settings, hdr ? 203.f : 0.f, 1000);
			const UINT slot = shader == port ? static_cast<UINT>(cs::render::kDisplayLutSlot) : 2u;
			if (blend) {
				ResolveGradeLuts(data, settings, volumes.sizes);
				context->CSSetSamplers(0, 1, volumes.sampler.GetAddressOf());
				context->CSSetShaderResources(slot, kLutCount, volumes.views.data());
			}
			context->UpdateSubresource(buffer, 0, nullptr, &data, 0, 0);
			context->CSSetConstantBuffers(1, 1, &buffer);
			context->CSSetShader(shader, nullptr, 0);
			context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
			context->Dispatch(edge / 8, edge / 8, edge / 8);
			if (blend) {
				const std::array<ID3D11ShaderResourceView*, kLutCount> none{};
				context->CSSetShaderResources(slot, kLutCount, none.data());
			}
			ID3D11UnorderedAccessView* empty = nullptr;
			context->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
			context->CopyResource(copy, lut);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Check(context->Map(copy, 0, D3D11_MAP_READ, 0, &mapped));
			for (unsigned z = 0; z < edge; ++z)
				for (unsigned y = 0; y < edge; ++y) {
					const auto* row = static_cast<const std::byte*>(mapped.pData) + z * mapped.DepthPitch + y * mapped.RowPitch;
					std::memcpy(cube.data() + edge * (edge * z + y), row, edge * sizeof(Cube::value_type));
				}
			context->Unmap(copy, 0);
		};

		unsigned failed = 0;
		for (std::size_t i = 0; i < functions.size(); ++i) {
			std::string error;
			const auto blob = cs::shader_test::CompileToBlob(source, { { "TONEMAP_FUNC", functions[i] } }, "cs_5_0", &error, root, "CSLUTGen");
			if (!blob)
				throw std::runtime_error(error);
			ComPtr<ID3D11ComputeShader> upstream;
			Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &upstream));
			auto curve = kCurves[i].value;
			if (curve == CurveId::kGT7)
				curve = CurveId::kOriginalGT7;
			const auto compare = [&](Settings s, bool hdr, const char* variant, bool calibrated = false, bool blend = false) {
				s.currentTonemapper = curve;
				run(upstream.Get(), s, hdr, original, blend);
				if (calibrated)
					s.currentTonemapper = CurveId::kGT7;
				run(port, s, hdr, actual, blend);
				unsigned changed = 0, negative = 0, invalid = 0;
				double squared = 0, maximum = 0, relative = 0;
				for (std::size_t p = 0; p < actual.size(); ++p)
					for (std::size_t c = 0; c < 3; ++c) {
						const double ref = DirectX::PackedVector::XMConvertHalfToFloat(original[p][c]);
						const double value = DirectX::PackedVector::XMConvertHalfToFloat(actual[p][c]);
						if (!std::isfinite(ref) || !std::isfinite(value) || value < 0) {
							++invalid;
							continue;
						}
						// EvaluateGrade guards negative channels before storing to the engine's colour target.
						negative += ref < 0;
						const double delta = std::abs(value - std::max(ref, 0.));
						changed += delta > 0;
						squared += delta * delta;
						maximum = std::max(maximum, delta);
						relative = std::max(relative, delta / std::max(1., ref));
					}
				const double rmse = std::sqrt(squared / (3. * static_cast<double>(actual.size())));
				std::printf("Skyrim grade %s %s %s: changed %u/%zu negative %u invalid %u RMSE %.9g max %.9g scaled %.9g\n",
					functions[i], hdr ? "HDR" : "SDR", variant, changed, 3 * actual.size(), negative, invalid, rmse, maximum, relative);
				// One binary16 step at unit scale and above. FO4's SDR calibration is intentionally different.
				if (invalid || (!calibrated && relative > 1. / 1024.))
					++failed;
			};
			for (bool hdr : { false, true }) {
				compare({}, hdr, "default");
				// Exercise a different working space, white point, log transfer and every exposed operator parameter.
				Settings custom;
				custom.exposureTemperatureTint = { 1.125f, 70, .05f };
				custom.channel_contrast = { .97f, 1, 1.03f };
				custom.oklchColorMixer3 = { .02f, 1.05f, .01f };
				custom.processColorSpace = 3;
				custom.logType = 1;
				const auto& params = kCurveParams[static_cast<unsigned>(curve)];
				custom.tonemapParams = params.defaults;
				custom.tonemapParams[0] = .75f;
				for (std::size_t n = 0; n < params.controls.size(); ++n) {
					const auto& control = params.controls[n];
					if (!control.label.empty()) {
						const float endpoint = params.defaults[n + 1] == control.maximum ? control.minimum : control.maximum;
						custom.tonemapParams[n + 1] = std::lerp(params.defaults[n + 1], endpoint, .125f);
					}
				}
				compare(custom, hdr, "custom");
				if (curve == CurveId::kPsychoV) {
					custom.displayLutWeights = { .05f, .15f, .1f, .2f };
					custom.displayLutInput1 = 5;
					custom.displayLutOutput1 = 2;
					custom.displayLutLog1 = 1;
					custom.displayLutInput2 = 3;
					custom.displayLutLog2 = 2;
					custom.displayLutLog3 = 3;
					custom.finishingLutWeights = volumes.values.finishingLutWeights;
					custom.finishingLutStrength = { .2f, .4f, .6f, .8f };
					compare(custom, hdr, "eight volumes", false, true);
				}
				if (curve == CurveId::kOpenDRT) {
					const auto presets = [&](const auto& list) {
						for (const auto& preset : list) {
							Settings s;
							for (std::size_t n = 0; n < preset.values.size(); ++n)
								(s.*kOpenDrtRows[1 + n / 8])[n % 8] = preset.values[n];
							compare(s, hdr, preset.label);
						}
					};
					presets(kLooks);
					presets(kTones);
				}
			}
			if (curve == CurveId::kOriginalGT7)
				compare({}, false, "calibrated", true);
		}
		context->CSSetShader(port, nullptr, 0);
		if (failed)
			throw std::runtime_error("Skyrim grading comparison failed");
	}

	float Evaluate(ID3D11DeviceContext* context, ID3D11Buffer* buffer, ID3D11Texture3D* lut, ID3D11UnorderedAccessView* output, ID3D11Texture3D* copy, Settings settings, float paperWhite = 0, float peak = 0)
	{
		Normalize(settings);
		const auto data = MakeGrade(settings, paperWhite, peak);
		context->UpdateSubresource(buffer, 0, nullptr, &data, 0, 0);
		context->CSSetConstantBuffers(1, 1, &buffer);
		context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
		context->Dispatch(8, 8, 8);
		output = nullptr;
		context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
		context->CopyResource(copy, lut);
		D3D11_MAPPED_SUBRESOURCE mapped{};
		Check(context->Map(copy, 0, D3D11_MAP_READ, 0, &mapped));
		float grey = 0;
		unsigned errors = 0;
		float previous = 0;
		for (unsigned z = 0; z < 64; ++z)
			for (unsigned y = 0; y < 64; ++y)
				for (unsigned x = 0; x < 64; ++x) {
					const auto* pixel = reinterpret_cast<const std::uint16_t*>(static_cast<const std::byte*>(mapped.pData) + mapped.DepthPitch * z + mapped.RowPitch * y + x * 8);
					for (unsigned c = 0; c < 3; ++c) {
						const auto value = DirectX::PackedVector::XMConvertHalfToFloat(pixel[c]);
						if (!std::isfinite(value) || value < 0)
							++errors;
					}
					if (pixel[3] != 0x3c00)
						++errors;
					if (x == y && y == z) {
						const auto value = DirectX::PackedVector::XMConvertHalfToFloat(pixel[0]);
						if (x == 28)
							grey = value;
						if (data.cinematic[0] > 0) {
							// Retain FO4's shadow slope and middle grey at the standard filmic toe.
							const auto film = [](double v) { return (v * (.15 * v + .05) + .004) / (v * (.15 * v + .5) + .06) - .02 / .30; };
							const double level = .18 * (std::exp2((x / 63. - 444. / 1023.) * 14) - std::exp2(-444. / 1023. * 14));
							if (value < previous - .001f || (level < .25 && std::abs(value - film(2 * level) / film(11.2)) > .0025))
								++errors;
						}
						previous = value;
					}
				}
		context->Unmap(copy, 0);
		if (paperWhite > 0) {
			std::printf("HDR %.0f/%.0f nits ", paperWhite, peak);
			if (!data.enableHDR || data.hdrPeakNits != std::max(paperWhite, peak) || data.hdrPaperWhiteNits != paperWhite)
				throw std::runtime_error("Invalid display range");
			if (settings.currentTonemapper == CurveId::kOriginalGT7 && peak > paperWhite && previous <= 1)
				throw std::runtime_error("GT7 HDR highlights clipped to SDR");
		}
		const auto name = kCurves[static_cast<unsigned>(settings.currentTonemapper)].text;
		std::printf("%s: grey %.5f, peak grey %.5f, %u errors\n", name.data(), grey, previous, errors);
		if (errors || grey < 0.001f || previous < grey)
			throw std::runtime_error("Invalid grade");
		return grey;
	}
}

void CheckBloom(ID3D11Device*, ID3D11DeviceContext*, const std::filesystem::path&, const std::filesystem::path&);

int TestGrading(const std::filesystem::path& root)
try {
	CheckExposureSettings();
	CheckSkyrimCurves();
	CheckGradeLutSettings();
	CheckVolumeLayout();
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	Check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
	CheckUchimura(device.Get(), context.Get(), root);
	std::string error;
	const auto blob = cs::shader_test::CompileToBlob(root / "FO4/PostProcessing/GradingLUT.cs.hlsl", {}, "cs_5_0", &error, root);
	if (!blob)
		throw std::runtime_error(error);
	ComPtr<ID3D11ComputeShader> shader;
	Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
	context->CSSetShader(shader.Get(), nullptr, 0);
	ComPtr<ID3D11ShaderReflection> reflection;
	Check(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf())));
	CheckGradeBindings(reflection.Get(), false);
	D3D11_BUFFER_DESC desc{ .ByteWidth = sizeof(ColorCB), .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
	ComPtr<ID3D11Buffer> buffer;
	Check(device->CreateBuffer(&desc, nullptr, &buffer));
	D3D11_TEXTURE3D_DESC texture{ 64, 64, 64, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0, 0 };
	ComPtr<ID3D11Texture3D> lut, copy;
	Check(device->CreateTexture3D(&texture, nullptr, &lut));
	ComPtr<ID3D11UnorderedAccessView> output;
	Check(device->CreateUnorderedAccessView(lut.Get(), nullptr, &output));
	texture.BindFlags = 0;
	texture.Usage = D3D11_USAGE_STAGING;
	texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	Check(device->CreateTexture3D(&texture, nullptr, &copy));
	const auto run = [&](const Settings& s) { return Evaluate(context.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get(), s); };
	Settings settings;
	for (const auto& curve : kCurves) {
		settings.currentTonemapper = curve.value;
		run(settings);
		Evaluate(context.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get(), settings, 203, 1000);
	}
	settings.currentTonemapper = CurveId::kOpenDRT;
	for (const auto& look : kLooks) {
		for (std::size_t i = 0; i < look.values.size(); ++i) (settings.*kOpenDrtRows[1 + i / 8])[i % 8] = look.values[i];
		run(settings);
	}
	run(CheckPreset());
	Evaluate(context.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get(), settings, 250, 200);
	settings.currentTonemapper = CurveId::kOriginalGT7;
	Evaluate(context.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get(), settings, 100, 600);
	settings.currentTonemapper = CurveId::kGT7;
	Evaluate(context.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get(), settings, 203, 400);
	const float start = run(settings);
	settings.exposureTemperatureTint[0] = 2;
	if (run(settings) <= start)
		throw std::runtime_error("Exposure did not increase grey");
	CompareSkyrimGrades(device.Get(), context.Get(), shader.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get());
	CheckCachedLuts(device.Get(), context.Get(), buffer.Get(), lut.Get(), output.Get(), copy.Get());
	CheckPostBindings(root);
	CheckComposite(device.Get(), context.Get(), root);
	CheckSources(device.Get(), context.Get(), root);
	CheckFocus(device.Get(), context.Get(), root);
	CheckExternal(device.Get(), context.Get(), root);
	CheckMasks(context.Get(), root);
	bool analytical = true;
	const auto fast = CheckFastFlare(device.Get(), context.Get(), root, "FO4/PostProcessing/LensFlare/lensflare.cs.hlsl", analytical);
	const auto fft = CheckFlare(device.Get(), context.Get(), root);
	if (const auto skyrim = SkyrimShaderRoot(); !skyrim.empty()) {
		CheckGradeCodes(device.Get(), context.Get(), root, skyrim);
		CheckFlareResolve(device.Get(), context.Get(), root, skyrim);
		if (CheckFastFlare(device.Get(), context.Get(), skyrim, "PostProcessing/LensFlare/lensflare.cs.hlsl", analytical) != fast)
			throw std::runtime_error("Fast flare differs from Skyrim");
		std::printf("Skyrim fast flare matched %zu FP16 channels across 7 threshold cases and 10 ghost masks\n", fast.size());
		if (CheckFlare(device.Get(), context.Get(), skyrim) != fft)
			throw std::runtime_error("FFT flare differs from Skyrim");
		std::printf("Skyrim FFT flare matched %zu FP16 channels across Quality and Ultra\n", fft.size());
	}
	if (!analytical)
		throw std::runtime_error("Unexpected fast flare threshold or ghost contribution");
	std::puts("Fast flare analytic threshold and ghost checks passed");
	CheckGlare(device.Get(), context.Get(), root);
	CheckBloom(device.Get(), context.Get(), root, SkyrimShaderRoot());
	return 0;
} catch (const std::exception& e) {
	std::fprintf(stderr, "%s\n", e.what());
	return 1;
}
