#include "../features/VanillaPBR/src/BlurMatchConstants.h"
#include "ParallelFor.h"
#include "Render/DirectionalShadowLightData.h"
#include "ShaderTestCache.h"
#include "Utils/ShaderCompile.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <d3dcompiler.h>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	namespace fs = std::filesystem;

	using Defines = std::vector<std::pair<const char*, const char*>>;
	// One runtime-selected choice per axis; an empty choice leaves the axis off.
	using Axis = std::vector<Defines>;

	struct Shader
	{
		const char* file;
		const char* profile = "cs_5_0";
		Defines fixed = {};
		std::vector<Axis> axes = {};
		const char* entry = "main";
	};

	Axis Toggle(const char* a_define, const char* a_value = "")
	{
		return { {}, { { a_define, a_value } } };
	}

	const std::vector<Axis> kScreenSpaceGIAxes{
		{ {}, { { "HALF_RES", "" } }, { { "QUARTER_RES", "" } } },
		Toggle("TEMPORAL_DENOISER"),
		Toggle("GI"),
		Toggle("GI_SPECULAR")
	};

	const std::vector<Axis> kSubsurfaceScatteringAxes{ { {}, { { "HORIZONTAL", "" } }, { { "BURLEY", "" } } } };

	// Runtime-compiled shaders with the defines their call sites select.
	const std::vector<Shader>& Shaders()
	{
		static const std::vector<Shader> shaders{
			{ "FO4/CanonicalDepthCS.hlsl" },
			{ "ISDepthOfField.hlsl", "ps_5_0", { { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" }, { "FO4_SKIP_DOF", "1" } }, { Toggle("FOGGED", "1") } },
			{ "ISBokehBlur.hlsl", "ps_5_0", { { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" }, { "FO4_SKIP_DOF", "1" }, { "COMPOSITE", "1" } }, { Toggle("FOGGED", "1") } },

			{ "FO4/DynamicCubemaps/PrepareCaptureCS.hlsl", "cs_5_0", {}, { Toggle("REFLECTIONS") } },
			{ "DynamicCubemaps/DetectCaptureLightingCS.hlsl", "cs_5_0", { { "DYNAMIC_CUBEMAPS_PREPARED_CAPTURE", "1" } } },
			{ "DynamicCubemaps/UpdateCubemapCS.hlsl", "cs_5_0", { { "DYNAMIC_CUBEMAPS_PREPARED_CAPTURE", "1" } }, { { {}, { { "REFLECTIONS", "" } }, { { "FAKEREFLECTIONS", "" } } } } },
			{ "DynamicCubemaps/InferCubemapCS.hlsl", "cs_5_0", {}, { { {}, { { "REFLECTIONS", "" } }, { { "FAKEREFLECTIONS", "" } } } } },
			{ "DynamicCubemaps/SpecularIrradianceCS.hlsl" },
			{ "FO4/CubemapPreviewCS.hlsl", "cs_5_0", {}, { Toggle("SINGLE_CHANNEL") } },

			{ "FO4/Effects11/PadBloom.ps.hlsl", "ps_5_0" },
			{ "FO4/Effects11/ColorCorrection.ps.hlsl", "ps_5_0" },
			{ "FO4/Effects11/ColorCorrection.cs.hlsl" },
			{ "Effects11/QuadVS.hlsl", "vs_4_0" },
			{ "Effects11/CopyPS.hlsl", "ps_5_0" },
			{ "Effects11/DownsamplePS.hlsl", "ps_5_0" },
			{ "Effects11/RaymarchVolumetricRaysPS.hlsl", "ps_5_0", { { "CLOUD_SHADOWS_SUN_DIRECTION", "SharedData::SunDirection.xyz" } }, { Toggle("TERRAIN_SHADOWS", "1"), Toggle("CLOUD_SHADOWS", "1") } },
			{ "Effects11/ApplyVolumetricRaysPS.hlsl", "ps_5_0" },
			{ "Effects11/BlurVolumetricRaysCS.hlsl", "cs_5_0", {}, { Toggle("HORIZONTAL", "1") } },
			{ "Effects11/SunRaysPS.hlsl", "ps_5_0", { { "MASK", "1" } }, { Toggle("CLOUD_SHADOWS", "1") } },
			{ "Effects11/SunRaysPS.hlsl", "ps_5_0", { { "BLUR", "1" } } },
			{ "Effects11/SunRaysPS.hlsl", "ps_5_0", { { "COMPOSITE", "1" } } },
			{ "Effects11/AdaptationSunMaskPS.hlsl", "ps_5_0" },
			{ "FO4/Effects11/Tonemap.ps.hlsl", "ps_5_0", {}, { { { { "OG", "1" } }, { { "NG", "1" } }, { { "AE", "1" } } }, { {}, { { "FADE", "1" } }, { { "FO4_UNFILTERED_GAMMA", "1" } } } } },

			{ "FO4/PostProcessing/GradingLUT.cs.hlsl" },
			{ "PostProcessing/PhysicalGlare/threshold.cs.hlsl", "cs_5_0", {}, {}, "CS_Threshold" },
			{ "PostProcessing/PhysicalGlare/aperture.cs.hlsl", "cs_5_0", {}, {}, "CS_Aperture" },
			{ "PostProcessing/PhysicalGlare/tearfilm.cs.hlsl", "cs_5_0", {}, {}, "CS_TearFilm" },
			{ "PostProcessing/PhysicalGlare/psf.cs.hlsl", "cs_5_0", {}, {}, "CS_ChromaticBlur" },
			{ "PostProcessing/PhysicalGlare/multiply.cs.hlsl", "cs_5_0", {}, {}, "CS_Multiply" },
			{ "PostProcessing/PhysicalGlare/pack.cs.hlsl", "cs_5_0", {}, {}, "CS_Pack" },
			{ "PostProcessing/PhysicalGlare/composite.cs.hlsl", "cs_5_0", {}, {}, "CS_Composite" },
			{ "PostProcessing/PhysicalGlare/fft.cs.hlsl", "cs_5_0", {}, { { { { "ROW_PASS", "1" } }, { { "COL_PASS", "1" } } }, { { { "FORWARD", "1" } }, { { "INVERSE", "1" } } }, { { { "FFT_SIZE", "128" } }, { { "FFT_SIZE", "256" } }, { { "FFT_SIZE", "512" } }, { { "FFT_SIZE", "1024" } } } }, "CS_FFT" },
			{ "PostProcessing/MotionBlur/motionblur_horizontalpass.cs.hlsl" },
			{ "PostProcessing/MotionBlur/motionblur_verticalpass.cs.hlsl" },
			{ "PostProcessing/MotionBlur/motionblur_neighborpass.cs.hlsl" },
			{ "PostProcessing/MotionBlur/motionblur_blurpass.cs.hlsl" },
			{ "FO4/ScreenSpaceGI/Preset.cs.hlsl", "cs_5_0", {}, { kScreenSpaceGIAxes[0], Toggle("TEMPORAL_DENOISER"), Toggle("GI") } },
			{ "FO4/ScreenSpaceGI/Preset.cs.hlsl", "cs_5_0", { { "THREE_QUARTER_RES", "" } }, { Toggle("TEMPORAL_DENOISER"), Toggle("GI") } },
			{ "FO4/ScreenSpaceGI/Working.cs.hlsl", "cs_5_0", {}, { kScreenSpaceGIAxes[0], { { { "SSGI_HISTORY", "" } }, { { "SSGI_BLUR", "" } } }, Toggle("TEMPORAL_DENOISER"), Toggle("GI") } },
			{ "FO4/ScreenSpaceGI/Working.cs.hlsl", "cs_5_0", { { "THREE_QUARTER_RES", "" } }, { { { { "SSGI_HISTORY", "" } }, { { "SSGI_BLUR", "" } } }, Toggle("TEMPORAL_DENOISER"), Toggle("GI") } },
			{ "FO4/ScreenSpaceGI/Pyramid.cs.hlsl", "cs_5_0", {}, { { {}, { { "HALF_RES", "" } }, { { "QUARTER_RES", "" } }, { { "THREE_QUARTER_RES", "" } } }, { { { "SSGI_DEPTH", "" }, { "LINEAR_FILTER", "" } }, { { "SSGI_RADIANCE", "" } }, { { "SSGI_NORMALS", "" } } } } },
			{ "FO4/ScreenSpaceGI/Resolve.cs.hlsl", "cs_5_0", {}, { { { { "HALF_RES", "" } }, { { "QUARTER_RES", "" } }, { { "THREE_QUARTER_RES", "" } } } } },
			{ "FO4/SubsurfaceScattering/LayersCS.hlsl" },
			{ "FO4/PostProcessing/Vignette.cs.hlsl" },
			{ "PostProcessing/fullscreen.hlsli", "vs_5_0", {}, {}, "FullscreenTriangleVS" },
			{ "PostProcessing/PhysicalLensImaging/focus.cs.hlsl", "cs_5_0", {}, {}, "UpdateFocus" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_CalculateCoC" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_CoCTileFlatten" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_CoCTileDilateH" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_CoCTileDilateV" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_Downsample" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_DownsampleLegacy" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_ReduceColorCoC" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_ReduceColor" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, { { { { "GATHER_RING_COUNT", "4" } }, { { "GATHER_RING_COUNT", "5" } } } }, "CS_FarGather" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, { { { { "GATHER_RING_COUNT", "4" } }, { { "GATHER_RING_COUNT", "5" } } } }, "CS_NearGather" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_FarBlur" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_NearBlur" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_GatherPostfilter" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_Combiner" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_PostSmoothing1" },
			{ "PostProcessing/DoF/dof.cs.hlsl", "cs_5_0", {}, {}, "CS_PostSmoothing2AndFocusing" },
			{ "PostProcessing/PhysicalLensFlare/flare.cs.hlsl", "cs_5_0", {}, {}, "Extract" },
			{ "PostProcessing/PhysicalLensFlare/flare.cs.hlsl", "cs_5_0", {}, {}, "PrepareRegions" },
			{ "PostProcessing/PhysicalLensFlare/flare.cs.hlsl", "cs_5_0", {}, {}, "ExtractLayers" },
			{ "PostProcessing/PhysicalLensFlare/flare.cs.hlsl", "cs_5_0", {}, {}, "SelectSources" },
			{ "PostProcessing/PhysicalLensFlare/flare.cs.hlsl", "cs_5_0", { { "PHYSICAL_LENS_AREA_LAYERS", "1" } }, {}, "BuildJobs" },
			{ "PostProcessing/PhysicalLensFlare/planning.cs.hlsl", "cs_5_0", {}, {}, "ExpandCachedJobs" },
			{ "PostProcessing/PhysicalLensFlare/planning.cs.hlsl", "cs_5_0", {}, {}, "RequestPlans" },
			{ "PostProcessing/PhysicalLensFlare/planning.cs.hlsl", "cs_5_0", {}, {}, "BakeRequestedPlans" },
			{ "PostProcessing/PhysicalLensFlare/beam.trace.cs.hlsl", "cs_5_0", { { "PHYSICAL_LENS_PLANNING", "1" } }, {}, "TraceBeams" },
			{ "PostProcessing/PhysicalLensFlare/beam.trace.cs.hlsl", "cs_5_0", { { "PHYSICAL_LENS_AREA_LAYERS", "1" } }, {}, "ShadeBeams" },
			{ "PostProcessing/PhysicalLensFlare/ghost_wave.cs.hlsl", "cs_5_0", {}, {}, "BuildMaterial" },
			{ "PostProcessing/PhysicalLensFlare/ghost_wave.cs.hlsl", "cs_5_0", {}, {}, "BuildField" },
			{ "PostProcessing/PhysicalLensFlare/ghost_wave.cs.hlsl", "cs_5_0", {}, {}, "Transform" },
			{ "PostProcessing/PhysicalLensFlare/ghost_wave.cs.hlsl", "cs_5_0", {}, {}, "Accumulate" },
			{ "PostProcessing/PhysicalLensFlare/flare.cs.hlsl", "cs_5_0", { { "PHYSICAL_LENS_PLANNING", "1" } }, {}, "ReduceGhosts" },
			{ "PostProcessing/PhysicalLensFlare/area.resolve.cs.hlsl", "cs_5_0", {}, {}, "ResolveArea" },
			{ "PostProcessing/PhysicalLensFlare/beam.hlsl", "vs_5_0", { { "PHYSICAL_LENS_AREA_LAYERS", "1" }, { "b5", "b1" } }, {}, "VSMain" },
			{ "PostProcessing/PhysicalLensFlare/beam.hlsl", "ps_5_0", { { "b5", "b1" } }, {}, "PSMain" },
			{ "PostProcessing/PhysicalLensFlare/beam.hlsl", "ps_5_0", { { "b5", "b1" } }, {}, "PSPackedViolet" },
			{ "PostProcessing/PhysicalLensFlare/beam.hlsl", "ps_5_0", { { "b5", "b1" } }, {}, "PSArea" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_detail.cs.hlsl", "cs_5_0", {}, {}, "BuildDetailedPupil" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_detail.cs.hlsl", "cs_5_0", {}, {}, "TransformDetailed" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_detail.cs.hlsl", "cs_5_0", {}, {}, "NormalizeDetailed" },
			{ "PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl", "cs_5_0", {}, {}, "PrefixTail" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_amplitude.cs.hlsl", "cs_5_0", {}, {}, "FilterAmplitudeSpectrum" },
			{ "PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl", "cs_5_0", {}, {}, "BuildCoreKernel" },
			{ "PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl", "cs_5_0", {}, {}, "BuildWaveMax" },
			{ "PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl", "cs_5_0", {}, {}, "ReduceWaveMax" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_detail.cs.hlsl", "cs_5_0", {}, {}, "PrefixDetailed" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_sources.cs.hlsl", "cs_5_0", {}, {}, "BuildWaveSources" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_sources.cs.hlsl", "cs_5_0", {}, {}, "BuildWaveTiles" },
			{ "PostProcessing/PhysicalLensImaging/diffraction_tail.cs.hlsl", "cs_5_0", {}, {}, "BuildWaveTail" },
			{ "PostProcessing/PhysicalLensImaging/trace.cs.hlsl", "cs_5_0", {}, {}, "BuildCameraMaps" },
			{ "PostProcessing/Border/border_clear_mv.cs.hlsl" },
			{ "FO4/PostProcessing/BorderMotion.cs.hlsl" },
			{ "PostProcessing/Camera/camera.ps.hlsl", "ps_5_0" },
			{ "PostProcessing/Camera/camera_finish.ps.hlsl", "ps_5_0" },
			{ "FO4/PostProcessing/BloomThreshold.ps.hlsl", "ps_5_0" },
			{ "PostProcessing/CODBloom/bloom.ps.hlsl", "ps_5_0", {}, { Toggle("FIRST_MIP", "1") }, "PS_Downsample" },
			{ "PostProcessing/CODBloom/bloom.ps.hlsl", "ps_5_0", {}, {}, "PS_Upsample" },
			{ "PostProcessing/HistogramAutoExposure/histogram.cs.hlsl", "cs_5_0", {}, {}, "CS_Histogram" },
			{ "PostProcessing/HistogramAutoExposure/histogram.cs.hlsl", "cs_5_0", {}, {}, "CS_Average" },
			{ "PostProcessing/LensFlare/lensflare.cs.hlsl", "cs_5_0", {}, {}, "CSThreshold" },
			{ "PostProcessing/LensFlare/lensflare.cs.hlsl", "cs_5_0", {}, {}, "CSGhostHalo" },
			{ "PostProcessing/LensFlare/lensflare.cs.hlsl", "cs_5_0", {}, {}, "CSFlareDown" },
			{ "PostProcessing/LensFlare/lensflare.cs.hlsl", "cs_5_0", {}, {}, "CSFlareUp" },
			{ "PostProcessing/LensFlare/lensflare_fft.cs.hlsl", "cs_5_0", {}, { { { { "ROW_PASS", "1" } }, { { "COL_PASS", "1" } } }, { { { "FORWARD", "1" } }, { { "INVERSE", "1" } } }, { { { "FFT_SIZE", "128" } }, { { "FFT_SIZE", "256" } }, { { "FFT_SIZE", "512" } }, { { "FFT_SIZE", "1024" } } } }, "CS_FFT" },
			{ "PostProcessing/LensFlare/lensflare_fft.cs.hlsl", "cs_5_0", {}, {}, "CSFFTThreshold" },
			{ "PostProcessing/LensFlare/lensflare_fft.cs.hlsl", "cs_5_0", {}, {}, "CSBokehPrepare" },
			{ "PostProcessing/LensFlare/lensflare_fft.cs.hlsl", "cs_5_0", {}, {}, "CS_Multiply" },
			{ "PostProcessing/LensFlare/lensflare_fft.cs.hlsl", "cs_5_0", {}, {}, "CSFFTGhostCompose" },
			{ "PostProcessing/LensFlare/lensflare_fft.cs.hlsl", "cs_5_0", { { "FIRST_GROUP", "1" } }, {}, "CSFFTGhostCompose" },
			{ "PostProcessing/LocalExposure/localexposure.cs.hlsl", "cs_5_0", {}, {}, "CSSetupLogLuminance" },
			{ "PostProcessing/LocalExposure/localexposure.cs.hlsl", "cs_5_0", {}, {}, "CSDownsampleLogLuminance" },
			{ "PostProcessing/LocalExposure/localexposure.cs.hlsl", "cs_5_0", {}, {}, "CSBlurHorizontal" },
			{ "PostProcessing/LocalExposure/localexposure.cs.hlsl", "cs_5_0", {}, {}, "CSBlurVertical" },
			{ "PostProcessing/LocalExposure/localexposure.cs.hlsl", "cs_5_0", {}, {}, "CSBuildLuminanceGrid" },
			{ "FO4/PostProcessing/Tonemap.ps.hlsl", "ps_5_0", {}, { { { { "OG", "1" } }, { { "NG", "1" } }, { { "AE", "1" } } }, Toggle("FADE", "1") } },
			{ "HDRDisplay/HDROutputCS.hlsl" },
			{ "HDRDisplay/PqToScRgbCS.hlsl" },
			{ "HDRDisplay/ScalePS.hlsl", "ps_5_0" },

			{ "GrassCollision/CollisionUpdateCS.hlsl" },

			{ "IBL/DiffuseIBLCS.hlsl" },

			{ "LightLimitFix/ClusterBuildingCS.hlsl" },
			{ "LightLimitFix/ClusterCullingCS.hlsl" },
			{ "FO4/LightLimitFix/LocalShadowCopyCS.hlsl" },

			{ "FrameGeneration/CopyDepthForFrameGenerationCS.hlsl" },

			{ "FO4/ScreenSpaceGI/Prepare.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/prefilterDepths.cs.hlsl", "cs_5_0", { { "LINEAR_FILTER", "" } }, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/radianceDisocc.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/prefilterRadiance.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/prefilterNormal.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/gi.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/blur.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },
			{ "ScreenSpaceGI/upsample.cs.hlsl", "cs_5_0", {}, kScreenSpaceGIAxes },

			{ "FO4/SubsurfaceScattering/PrepareCS.hlsl" },
			{ "SubsurfaceScattering/DiffuseExtractionCS.hlsl", "cs_5_0", {}, { Toggle("BURLEY") } },
			{ "SubsurfaceScattering/SeparableSSSCS.hlsl", "cs_5_0", {}, kSubsurfaceScatteringAxes },

			// The shader's sample count is a scaled runtime value; compile its bounds.
			{ "ScreenSpaceShadows/RaymarchCS.hlsl", "cs_5_0", { { "TERRAIN_BLENDING", "" } }, { { { { "SAMPLE_COUNT", "8" } }, { { "SAMPLE_COUNT", "480" } } } } },

			{ "Skylighting/UpdateProbesCS.hlsl", "cs_5_0", { { "SKYLIGHTING_SUN_CASCADES", cs::engine::kSunCascadesDefine } } },
			{ "FO4/Skylighting/DebugCS.hlsl", "cs_5_0", {}, { Toggle("SKYLIGHTING_UP_VISIBILITY", "1") } },

			{ "TerrainShadows/ShadowUpdate.cs.hlsl" },
			{ "TerrainShadows/ShadowStatistics.cs.hlsl" },

			{ "FO4/VanillaPBR/BlurDetailCS.hlsl", "cs_5_0", cs::features::vanilla_pbr::kBlurMatchShaderDefines },
			{ "FO4/VanillaPBR/BlurMatchCS.hlsl", "cs_5_0", cs::features::vanilla_pbr::kBlurMatchShaderDefines },

			{ "VolumetricShadows/DownsampleShadowCS.hlsl", "cs_5_0", {}, { { { { "DOWNSAMPLE_SHADOW_MIP0", "1" } }, { { "DOWNSAMPLE_SHADOW_MIP1", "1" } } } } },
			{ "FO4/VolumetricShadows/ShadowPreviewCS.hlsl" },
			{ "VolumetricShadows/BlurShadowCS.hlsl", "cs_5_0", {}, { { { { "BLUR_HORIZONTAL", "1" } }, { { "BLUR_VERTICAL", "1" } } } } },

			{ "FO4/Upscaling/EncodeTexturesCS.hlsl", "cs_5_0", { { "DEPTH_OUTPUT", "1" } }, { { {}, { { "DLSS", "" } }, { { "FSR", "" } } } } },
			{ "FO4/Upscaling/ReactiveMaskCS.hlsl" },
			{ "FO4/Upscaling/SanitizeColorCS.hlsl" },
			{ "FO4/Upscaling/DepthRefractionUpscalePS.hlsl", "ps_5_0", {} },
			{ "FO4/Upscaling/ChainInputsUpscalePS.hlsl", "ps_5_0" },
			{ "FO4/Upscaling/AboveWaterStencilUpscalePS.hlsl", "ps_5_0" },
			{ "ZPrePass.hlsl", "ps_5_0", { { "ALPHA_TEST", "" } } },
			{ "FO4/Upscaling/UpscaleVS.hlsl", "vs_5_0" },
			{ "Upscaling/SpatialFallbackPS.hlsl", "ps_5_0" },
			{ "FO4/Upscaling/ScRGBConvertPS.hlsl", "ps_5_0", {}, { Toggle("TO_SCRGB", "1") } },
			{ "Upscaling/OverrideDepthCS.hlsl" },
			{ "Upscaling/OverrideLinearDepthCS.hlsl" },
			{ "Upscaling/RCAS/RCAS.hlsl", "cs_5_1" },

			{ "FO4/FullscreenVS.hlsl", "vs_5_0" },
			{ "ZPrePass.hlsl", "vs_5_0", { { "OFFSET_DEPTH", "" } } },
			{ "FO4/OccluderBatchVS.hlsl", "vs_5_0", {}, { Toggle("MERGE_INSTANCED"), Toggle("ALPHA_TEST") } },
			{ "FO4/OccluderBatchAlphaPS.hlsl", "ps_5_0" },
			{ "FO4/OccluderBatchCompareCS.hlsl" },
			{ "FO4/OccluderCullCS.hlsl" },

			{ "FO4/CloudShadows/DebugOverlay.hlsl", "ps_5_0", { { "CLOUD_SHADOWS", "1" } }, { { { {}, { { "CLOUD_SKY_OVERLAY", "1" } }, { { "CLOUD_LAYERS", "1" } } } } } },
			{ "FO4/WaterEffects/Debug.hlsl", "ps_5_0", {}, { Toggle("WATER_SUBMERSION_DEBUG", "1") } }
		};
		return shaders;
	}

	struct Job
	{
		const Shader* shader;
		Defines defines;
	};

	std::vector<Job> Expand(const std::vector<Shader>& a_shaders)
	{
		std::vector<Job> jobs;
		for (const auto& shader : a_shaders) {
			std::vector<Defines> variants{ shader.fixed };
			for (const auto& axis : shader.axes) {
				std::vector<Defines> next;
				for (const auto& variant : variants) {
					for (const auto& choice : axis) {
						auto combined = variant;
						combined.insert(combined.end(), choice.begin(), choice.end());
						next.push_back(std::move(combined));
					}
				}
				variants = std::move(next);
			}
			for (auto& defines : variants)
				jobs.push_back({ &shader, std::move(defines) });
		}
		return jobs;
	}

	std::string Key(std::string a_path)
	{
		std::ranges::transform(a_path, a_path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return a_path;
	}

	// Root-level files are injection targets owned by StockShaderIdentityTests.
	std::vector<std::string> UncoveredSources(const fs::path& a_root)
	{
		std::set<std::string> listed;
		for (const auto& shader : Shaders())
			listed.insert(Key(shader.file));

		std::vector<std::string> uncovered;
		for (const auto& entry : fs::recursive_directory_iterator(a_root)) {
			if (!entry.is_regular_file() || entry.path().extension() != ".hlsl")
				continue;
			const auto relative = entry.path().lexically_relative(a_root);
			if (!relative.has_parent_path() || *relative.begin() == "Common")
				continue;
			// RenoDX ships headers as .hlsl. GradingLUT includes the shared grading entry point.
			if (relative == "FO4/PostProcessing/ColorGrading/colorgrading.hlsl" ||
				relative == "FO4/PostProcessing/ColorGrading/Include/renodx/tonemap/psychov_35.hlsl" ||
				relative == "PostProcessing/ColorGrading/colorgrading.hlsl" ||
				relative.generic_string().starts_with("PostProcessing/ColorGrading/Include/renodx/"))
				continue;
			if (!listed.contains(Key(relative.generic_string())))
				uncovered.push_back(relative.generic_string());
		}
		return uncovered;
	}

	std::string Describe(const Job& a_job)
	{
		auto text = std::string(a_job.shader->file) + " " + a_job.shader->profile + " " + a_job.shader->entry;
		for (const auto& [name, value] : a_job.defines)
			text += std::string(" ") + name + "=" + value;
		return text;
	}

	std::string Compile(const Job& a_job, const fs::path& a_root)
	{
		std::string error;
		const auto path = a_root / a_job.shader->file;
		if (cs::shader_test::CompileToBlob(path, a_job.defines, a_job.shader->profile, &error, a_root, a_job.shader->entry))
			return {};
		return error.substr(0, error.find('\n'));
	}
}

void CheckCamera(const std::filesystem::path& root);
void CheckExposure(const std::filesystem::path& root);
void CheckOptics(const std::filesystem::path& root);
int TestGrading(const std::filesystem::path& a_root);
int TestWorldShaders(const std::filesystem::path& a_root);
int main(int a_argc, char** a_argv)
{
	if (a_argc == 3) {
		const std::string_view test(a_argv[1]);
		try {
			if (test == "--grading")
				return TestGrading(a_argv[2]);
			if (test == "--world")
				return TestWorldShaders(a_argv[2]);
			if (test == "--camera")
				CheckCamera(a_argv[2]);
			else if (test == "--exposure")
				CheckExposure(a_argv[2]);
			else if (test == "--optics")
				CheckOptics(a_argv[2]);
			else
				throw std::invalid_argument("Unknown shader test");
			return 0;
		} catch (const std::exception& e) {
			std::fprintf(stderr, "%s\n", e.what());
			return 1;
		}
	}
	if (a_argc != 2) {
		std::fprintf(stderr, "Usage: RuntimeShaderTests <shader-root>\n");
		return 1;
	}
	const fs::path root(a_argv[1]);

	const auto uncovered = UncoveredSources(root);
	for (const auto& file : uncovered)
		std::printf("not listed in RuntimeShaderTests.cpp: %s\n", file.c_str());

	const auto jobs = Expand(Shaders());
	std::vector<std::string> failures(jobs.size());
	const auto start = std::chrono::steady_clock::now();
	ParallelFor(jobs.size(), [&](std::size_t index) { failures[index] = Compile(jobs[index], root); });
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

	std::size_t failed = 0;
	for (std::size_t i = 0; i < jobs.size(); ++i) {
		if (failures[i].empty())
			continue;
		++failed;
		std::printf("%s: %s\n", Describe(jobs[i]).c_str(), failures[i].c_str());
	}
	cs::shader_test::ReportCache();
	std::printf("Runtime shaders: %zu passed, %zu failed, %zu uncovered; %.3fs wall time (%u threads)\n",
		jobs.size() - failed, failed, uncovered.size(), seconds, ParallelThreadCount());
	return failed == 0 && uncovered.empty() ? 0 : 1;
}
