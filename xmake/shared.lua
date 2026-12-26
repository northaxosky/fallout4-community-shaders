function main(target)
    local shared = {
        root = "extern/community-shaders-shared",
        shaders = {
            "package/Shaders/Common/DummyVSTexCoord.hlsl",
            "package/Shaders/Common/FrameBuffer.hlsli",
            "package/Shaders/Common/Math.hlsli",
            "package/Shaders/Common/Game.hlsli",
            "package/Shaders/Common/Color.hlsli",
            "package/Shaders/Common/DisplayMapping.hlsli",
            "package/Shaders/Common/ColorManagement.hlsli",
            "package/Shaders/Common/ColorSpaces.hlsli",
            "package/Shaders/Common/TransferFunctions.hlsli",
            "package/Shaders/Common/FastMath.hlsli",
            "package/Shaders/Common/FlareOcclusion.hlsli",
            "package/Shaders/Common/SharedData.hlsli",
            "package/Shaders/Common/BRDF.hlsli",
            "package/Shaders/Common/GBuffer.hlsli",
            "package/Shaders/Common/LightDisk.hlsli",
            "package/Shaders/Common/PreExposure.hlsli",
            "package/Shaders/Common/Random.hlsli",
            "package/Shaders/Common/Shading.hlsli",
            "package/Shaders/Common/ShadowSampling.hlsli",
            "package/Shaders/Common/SunDisc.hlsli",
            "package/Shaders/Common/Spherical Harmonics/SphericalHarmonics.hlsli",
            "features/Cloud Shadows/Shaders/CloudShadows/CloudShadows.hlsli",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/CaptureCommon.hlsli",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/CubemapCommon.hlsli",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/DetectCaptureLightingCS.hlsl",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/DynamicCubemaps.hlsli",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/InferCubemapCS.hlsl",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/SpecularIrradianceCS.hlsl",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/UpdateCubemapCS.hlsl",
            "features/Dynamic Cubemaps/Shaders/DynamicCubemaps/defaultcubemap.dds",
            "features/Effects11/Shaders/Effects11/AdaptationSunMaskPS.hlsl",
            "features/Effects11/Shaders/Effects11/ApplyVolumetricRaysPS.hlsl",
            "features/Effects11/Shaders/Effects11/BlurVolumetricRaysCS.hlsl",
            "features/Effects11/Shaders/Effects11/ColorCorrectionCS.hlsl",
            "features/Effects11/Shaders/Effects11/CopyPS.hlsl",
            "features/Effects11/Shaders/Effects11/DownsamplePS.hlsl",
            "features/Effects11/Shaders/Effects11/ProceduralSun.hlsli",
            "features/Effects11/Shaders/Effects11/QuadVS.hlsl",
            "features/Effects11/Shaders/Effects11/RaymarchVolumetricRaysPS.hlsl",
            "features/Effects11/Shaders/Effects11/SkyScattering.hlsli",
            "features/Effects11/Shaders/Effects11/SunRaysPS.hlsl",
            "features/Extended Materials/Shaders/ExtendedMaterials",
            "features/Grass Collision/Shaders/GrassCollision/CollisionUpdateCS.hlsl",
            "features/Grass Collision/Shaders/GrassCollision/GrassCollision.hlsli",
            "features/HDR Display/Shaders/HDRDisplay/HDROutputCS.hlsl",
            "features/HDR Display/Shaders/HDRDisplay/HDRSun.hlsli",
            "features/Hair Specular/Shaders/Hair/HairShading.hlsli",
            "features/Hair Specular/Shaders/Hair/TangentShift.dds",
            "features/IBL/Shaders/IBL/DiffuseIBLCS.hlsl",
            "features/IBL/Shaders/IBL/IBL.hlsli",
            "features/Post Processing/Shaders/PostProcessing/common.hlsli",
            "features/Post Processing/Shaders/PostProcessing/DoF/bokehshapes",
            "features/Post Processing/Shaders/PostProcessing/DoF/dof.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/DoF/dof_gather_kernel.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/area.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/area.resolve.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/beam.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/beam.trace.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/exposure.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/flare.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/ghost_wave.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/optics.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/planning.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensFlare/reconstruction.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/aperture.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_amplitude.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_boundary.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_detail.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_domain.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_parameters.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_sampling.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_sources.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/diffraction_tail.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/dispersion.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/focus.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/mapping.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/microstructure.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/regions.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/spectrum.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/surface_diffraction.hlsli",
            "features/Post Processing/Shaders/PostProcessing/PhysicalLensImaging/trace.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/Border/border_clear_mv.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/Camera",
            "features/Post Processing/Shaders/PostProcessing/CODBloom/bloom.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/HistogramAutoExposure/histogram.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/HistogramAutoExposure/common.hlsli",
            "features/Post Processing/Shaders/PostProcessing/LensFlare/lensflare_fft.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/LocalExposure/localexposure.cs.hlsl",
            "package/Shaders/Common/MotionBlur.hlsli",
            "features/Post Processing/Shaders/PostProcessing/MotionBlur",
            -- The FO4 composite returns a signed correction to the cinematic draw.
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/aperture.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/fft.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/multiply.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/pack.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/psf.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/tearfilm.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/PhysicalGlare/threshold.cs.hlsl",
            "features/Post Processing/Shaders/PostProcessing/ColorGrading",
            "features/Post Processing/Shaders/PostProcessing/fullscreen.hlsli",
            "features/Skylighting/Shaders/Skylighting/Skylighting.hlsli",
            "features/Skylighting/Shaders/Skylighting/UpdateProbesCS.hlsl",
            "features/Screen Space GI/Shaders/ScreenSpaceGI",
            "features/Subsurface Scattering/Shaders/SubsurfaceScattering",
            "features/Light Limit Fix/Shaders/LightLimitFix/Common.hlsli",
            "features/Light Limit Fix/Shaders/LightLimitFix/Attenuation.hlsli",
            "features/Light Limit Fix/Shaders/LightLimitFix/LightLimitFix.hlsli",
            "features/Light Limit Fix/Shaders/LightLimitFix/ClusterBuildingCS.hlsl",
            "features/Light Limit Fix/Shaders/LightLimitFix/ClusterCullingCS.hlsl",
            "features/Screen-Space Shadows/Shaders/ScreenSpaceShadows/RaymarchCS.hlsl",
            "features/Screen-Space Shadows/Shaders/ScreenSpaceShadows/bend_sss_gpu.hlsli",
            "features/Screen-Space Shadows/Shaders/ScreenSpaceShadows/ScreenSpaceShadows.hlsli",
            "features/Terrain Blending/Shaders/TerrainBlending/TerrainBlending.hlsli",
            "features/Terrain Shadows/Shaders/TerrainShadows/ShadowUpdate.cs.hlsl",
            "features/Terrain Shadows/Shaders/TerrainShadows/TerrainShadows.hlsli",
            "features/Terrain Variation/Shaders/TerrainVariation/TerrainVariation.hlsli",
            "features/Upscaling/Shaders/Upscaling/RCAS/RCAS.hlsl",
            "features/Volumetric Shadows/Shaders/VolumetricShadows/BlurShadowCS.hlsl",
            "features/Volumetric Shadows/Shaders/VolumetricShadows/DownsampleShadowCS.hlsl",
            "features/Volumetric Shadows/Shaders/VolumetricShadows/VolumetricShadows.hlsli",
            "features/Water Effects/Shaders/WaterEffects/watercaustics.dds",
            "features/Water Effects/Shaders/WaterEffects/WaterCaustics.hlsli",
            "features/Water Effects/Shaders/WaterEffects/WaterParallax.hlsli"
        },
        sources = {
            "src/Profiler.h",
            "src/Profiler.cpp",
            "src/Features/CloudCaptureWindow.h",
            "src/Features/PerformanceOverlay/DrawCallRow.h",
            "src/Features/PerformanceOverlay/CircularBuffer.h",
            "src/Features/PerformanceOverlay/ABTesting/ABTestAggregator.h",
            "src/Features/PerformanceOverlay/ABTesting/ABTestAggregator.cpp",
            "src/Features/RemoteControl/DevFlags.h",
            "src/Features/RemoteControl/DevFlags.cpp",
            "src/Features/RemoteControl/NvPerf.h",
            "src/Features/RemoteControl/NvPerf.cpp",
            "src/Features/RemoteControl/NvPerfHost.h",
            "src/Features/UnifiedWater/LoadWatchdog.h",
            "src/Features/UnifiedWater/LoadWatchdog.cpp",
            "src/Utils/PerfUtils.h",
            "src/Utils/WinApi.h",
            "src/Utils/WinApi.cpp",
            "src/Utils/SphericalHarmonics.h",
            "src/Utils/SphericalHarmonics.cpp",
            "src/Utils/VTableHookFallback.h",
            "src/Utils/VTableHookFallback.cpp",
            "src/Features/ScreenSpaceShadows/bend_sss_cpu.h"
        },
        licenses = {
            "package/SKSE/Plugins/CommunityShaders/Licenses/LICENSE-SebH-MIT.txt"
        },
        includedirs = {
            "src",
            "src/Features/ScreenSpaceShadows",
            "extern/sk_hdr_png/include"
        }
    }
    local root = path.join(os.projectdir(), shared.root)
    local seen = {}
    local function checked(entry, directory)
        assert(not entry:find("[*?]") and not path.is_absolute(entry)
            and not entry:find("..", 1, true),
            "shared entries must be explicit relative paths: " .. entry)
        local source = path.join(root, entry)
        assert(directory and os.isdir(source) or not directory and os.isfile(source),
            "shared entry missing: " .. entry)
        local key = entry:gsub("\\", "/"):lower()
        assert(not seen[key], "duplicate shared entry: " .. entry)
        seen[key] = true
        return source
    end
    for _, entry in ipairs(shared.shaders) do
        checked(entry, os.isdir(path.join(root, entry)))
    end
    for _, entry in ipairs(shared.sources) do
        local source = checked(entry, false)
        local extension = path.extension(source):lower()
        assert(extension == ".h" or extension == ".hpp" or extension == ".cpp",
            "unsupported shared C++ entry: " .. entry)
        if target then
            target:add(extension == ".cpp" and "files" or "headerfiles", source)
        end
    end
    for _, entry in ipairs(shared.licenses) do
        local source = checked(entry, false)
        if target then
            target:add("installfiles", source,
                { prefixdir = "F4SE/Plugins/FO4CommunityShaders/Licenses" })
        end
    end
    for _, entry in ipairs(shared.includedirs) do
        local directory = checked(entry, true)
        if target then
            target:add("includedirs", directory)
        end
    end
    if target then
        target:add("sysincludedirs", path.join(os.projectdir(), "extern/Streamline/external/json/include"))
    end
    return shared
end
