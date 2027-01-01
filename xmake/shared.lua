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
            "package/Shaders/Common/Glints",
            "package/Shaders/Common/HiZ/GrassHiZCS.hlsl",
            "package/Shaders/Common/HiZ/SPD.hlsl",
            "package/Shaders/Common/LightDisk.hlsli",
            "package/Shaders/Common/LightingCommon.hlsli",
            "package/Shaders/Common/PBR.hlsli",
            "package/Shaders/Common/PBRMath.hlsli",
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
            "features/Effects11/Shaders/Effects11/CopyPS.hlsl",
            "features/Effects11/Shaders/Effects11/DownsamplePS.hlsl",
            "features/Effects11/Shaders/Effects11/ProceduralSun.hlsli",
            "features/Effects11/Shaders/Effects11/QuadVS.hlsl",
            "features/Effects11/Shaders/Effects11/RaymarchVolumetricRaysPS.hlsl",
            "features/Effects11/Shaders/Effects11/SkyScattering.hlsli",
            "features/Effects11/Shaders/Effects11/SunRaysPS.hlsl",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterials.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterialsHeightPyramid.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterialsHeightPyramidLayout.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterialsHeightTrace.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterialsParallaxCore.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterialsTerrain.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/ExtendedMaterialsTerrainBlend.hlsli",
            "features/Extended Materials/Shaders/ExtendedMaterials/HeightPyramid.cs.hlsl",
            "features/Grass Collision/Shaders/GrassCollision/CollisionUpdateCS.hlsl",
            "features/Grass Collision/Shaders/GrassCollision/GrassCollision.hlsli",
            "features/Grass Collision/Shaders/GrassCollision/GrassWind.hlsli",
            "features/Grass Lighting/Shaders/GrassLighting/GrassLighting.hlsli",
            "features/HDR Display/Shaders/HDRDisplay/HDROutputCS.hlsl",
            "features/HDR Display/Shaders/HDRDisplay/HDRSun.hlsli",
            "features/Hair Specular/Shaders/Hair/HairShading.hlsli",
            "features/Hair Specular/Shaders/Hair/TangentShift.dds",
            "features/IBL/Shaders/IBL/DiffuseIBLCS.hlsl",
            "features/IBL/Shaders/IBL/IBL.hlsli",
            "features/Post Processing/Shaders/PostProcessing/fullscreen.hlsli",
            "features/Real Rain/Shaders/RealRain/Curtains.hlsl",
            "features/Real Rain/Shaders/RealRain/DropLight.hlsli",
            "features/Real Rain/Shaders/RealRain/DropSkyLight.hlsl",
            "features/Real Rain/Shaders/RealRain/Layers.hlsl",
            "features/Real Rain/Shaders/RealRain/NearDrop.hlsli",
            "features/Real Rain/Shaders/RealRain/Raindrop.hlsli",
            "features/Real Rain/Shaders/RealRain/Raindrops.png",
            "features/Skin/Shaders/Skin/SkinShading.hlsli",
            "features/Skin/Shaders/Skin/skin_detail_n.dds",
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
            "features/Screen-Space Shadows/Shaders/ScreenSpaceShadows/LocalContactCS.hlsl",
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
            "features/Water Effects/Shaders/WaterEffects/WaterParallax.hlsli",
            "features/Wetness Effects/Shaders/WetnessEffects/optimized-ggx.hlsli",
            "features/Wetness Effects/Shaders/WetnessEffects/WetnessEffects.hlsli"
        },
        sources = {
            "src/Profiler.h",
            "src/Profiler.cpp",
            "src/Features/CloudCaptureWindow.h",
            "src/Features/GrassOptimizations/GrassClump.h",
            "src/Features/GrassOptimizations/GrassClump.cpp",
            "src/Features/PerformanceOverlay/DrawCallRow.h",
            "src/Features/PerformanceOverlay/CircularBuffer.h",
            "src/Features/PerformanceOverlay/ABTesting/ABTestAggregator.h",
            "src/Features/PerformanceOverlay/ABTesting/ABTestAggregator.cpp",
            "src/Features/RealRain/RainModel.h",
            "src/Features/RealRain/RainModel.cpp",
            "src/Features/RealRain/TextureFootprint.h",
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
            "src/Wind.h",
            "src/Wind.cpp",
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
    return shared
end
