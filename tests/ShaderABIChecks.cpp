#include "ShaderABIChecks.h"

#include "../features/CloudShadows/src/ShaderDefines.h"
#include "../features/Effects11/src/ShaderDefines.h"
#include "../features/LightLimitFix/src/LightData.h"
#include "../features/VanillaPBR/src/BlurMatchConstants.h"
#include "../features/VanillaPBR/src/ShaderDefines.h"
#include "../features/VolumetricShadows/src/ShaderDefines.h"
#include "../features/Wind/src/GrassWindConstants.h"
#include "Render/CinematicPass.h"
#include "Render/DirectionalShadowLightData.h"
#include "Render/ForwardDraw.h"
#include "Render/PrepassLane.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ScreenSpaceGIConstants.h"
#include "ShaderTestCache.h"
#include "SubsurfaceScatteringConstants.h"
#include "Utils/ShaderResourceUse.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace
{
	using cs::engine::CinematicPass;
	using cs::engine::GetCinematicPass;
	static_assert(GetCinematicPass("ISHDR", "BSImagespaceShaderHDRTonemapBlendCinematic", false, false) == CinematicPass::kNormal);
	static_assert(GetCinematicPass("ISHDR", "BSImagespaceShaderHDRTonemapBlendCinematicFade", false, false) == CinematicPass::kFade);
	static_assert(GetCinematicPass("ISGamma", "BSImagespaceShaderGammaCorrectLUT", false, false) == CinematicPass::kGamma);
	static_assert(GetCinematicPass("ISDepthOfField", "BSImagespaceShaderDepthOfFieldFogged", false, true) == CinematicPass::kDepthFog);
	static_assert(GetCinematicPass("ISDepthOfField", "BSImagespaceShaderDepthOfFieldFogged", false, false) == CinematicPass::kCount);
	static_assert(GetCinematicPass("ISBokehBlur", "BSImagespaceShaderBokehDepthOfFieldPass4", false, false) == CinematicPass::kCount);
	static_assert(GetCinematicPass("ISBokehBlur", "BSImagespaceShaderBokehDepthOfFieldPass4", true, true) == CinematicPass::kBokehFog);

	// A test-only shader; it compiles against the staged tree but is never staged.
	const std::filesystem::path& ProbeShader()
	{
		static const auto path = std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "SharedDataProbe.hlsl";
		return path;
	}

	struct ABIField
	{
		const char* name;
		std::size_t offset, size;
	};

#define ABI(type, member) \
	ABIField { #member, offsetof(type, member), sizeof(type::member) }

	std::string CheckStructLayout(ID3D11ShaderReflectionType* a_type, std::span<const ABIField> a_fields)
	{
		D3D11_SHADER_TYPE_DESC desc{};
		if (FAILED(a_type->GetDesc(&desc)) || desc.Members != a_fields.size())
			return "struct member count mismatch";
		for (UINT index = 0; index < desc.Members; ++index) {
			const auto* name = a_type->GetMemberTypeName(index);
			const auto expected = std::ranges::find_if(a_fields, [&](const auto& a_field) { return std::string_view(name) == a_field.name; });
			D3D11_SHADER_TYPE_DESC member{};
			if (expected == a_fields.end() || FAILED(a_type->GetMemberTypeByIndex(index)->GetDesc(&member)))
				return std::string(name) + ": missing struct member";
			const UINT element = member.Class == D3D_SVC_MATRIX_ROWS    ? 16 * member.Rows :
			                     member.Class == D3D_SVC_MATRIX_COLUMNS ? 16 * member.Columns :
			                                                              4 * member.Rows * member.Columns;
			// HLSL array elements each start a register; only the last is unpadded.
			const UINT size = member.Elements ? 16 * (member.Elements - 1) + element : element;
			if (member.Offset != expected->offset || size != expected->size)
				return std::string(name) + ": struct offset/size mismatch";
		}
		return {};
	}

	std::string CheckSubstrateBlocks(ID3D11ShaderReflection* a_reflection)
	{
		using namespace cs::render;
		// The local alias checks each descriptor against the real C++ member.
#define F(Field) ABI(T, Field)
#define FIELDS(Type, ...) [] { using T = Type; return std::array{ __VA_ARGS__ }; }()
		const auto grass = FIELDS(GrassLightingSettings, F(Glossiness), F(SpecularStrength), F(SubsurfaceScatteringAmount), F(OverrideComplexGrassSettings),
			F(BasicGrassBrightness), F(ComplexGrassThreshold), F(MidLODBrightness), F(FarLODBrightness),
			F(PBRWrappedLightingAmount), F(SubsurfaceBalance), F(CanopyOcclusion), F(ClumpShading));
		const auto material = FIELDS(CPMSettings, F(EnableComplexMaterial), F(EnableParallax), F(EnableTerrainParallax), F(EnableHeightBlending),
			F(EnableShadows), F(EnableParallaxWarpingFix), F(pad0));
		const auto cube = FIELDS(CubemapCreatorSettings, F(Enabled), F(pad0), F(CubemapColor));
		const auto terrain = FIELDS(TerraOccSettings, F(EnableTerrainShadow), F(Scale), F(ZRange), F(Offset), F(ZBlur), F(pad0));
		const auto lights = FIELDS(LightLimitFixSettings, F(EnableLightsVisualisation), F(LightsVisualisationMode), F(pad0), F(ClusterSize),
			F(EnableLocalShadows), F(LocalShadowSamples), F(LocalShadowFilterRadius), F(LocalShadowTexelSize));
		const auto wetness = FIELDS(WetnessEffectsSettings, F(OcclusionViewProj), F(Time), F(Raining), F(Wetness), F(PuddleWetness), F(EnableWetnessEffects),
			F(MaxRainWetness), F(MaxPuddleWetness), F(MaxShoreWetness), F(ShoreRange), F(PuddleRadius), F(PuddleMaxAngle), F(PuddleMinWetness),
			F(MinRainWetness), F(SkinWetness), F(WeatherTransitionSpeed), F(EnableRaindropFx), F(EnableSplashes), F(EnableRipples), F(EnableVanillaRipples),
			F(RaindropFxRange), F(RaindropGridSizeRcp), F(RaindropIntervalRcp), F(RaindropChance), F(SplashesLifetime), F(SplashesStrength),
			F(SplashesMinRadius), F(SplashesMaxRadius), F(RippleStrength), F(RippleRadius), F(RippleBreadth), F(RippleLifetimeRcp), F(WallRainDensity),
			F(WallRainDropSize), F(WallRainSpeed), F(WallRainLayering), F(WallRainNormalStrength), F(WallRainWetness), F(WallRainDarkening),
			F(EnableWallRain), F(WallRainTrailLength), F(LoadedArea));
		const auto sky = FIELDS(SkylightingSettings, F(OcclusionViewProj), F(ZenithViewProj), F(OcclusionSHBasis4Pi), F(PosOffset), F(ArrayOrigin),
			F(ValidMargin), F(ZenithOffset), F(ZenithValid), F(MinDiffuseVisibility), F(MinSpecularVisibility), F(AccumulateOcclusion), F(pad0));
		const auto cloud = FIELDS(CloudShadowsSettings, F(Opacity), F(pad0));
		const auto lod = FIELDS(LODBlendingSettings, F(LODTerrainBrightness), F(LODObjectBrightness), F(LODObjectSnowBrightness),
			F(DisableTerrainVertexColors), F(LODTerrainGamma), F(LODObjectGamma), F(LODObjectSnowGamma), F(pad0));
		const auto hair = FIELDS(HairSpecularSettings, F(Enabled), F(HairGlossiness), F(SpecularMult), F(DiffuseMult), F(EnableTangentShift),
			F(PrimaryTangentShift), F(SecondaryTangentShift), F(HairSaturation), F(SpecularIndirectMult), F(DiffuseIndirectMult), F(BaseColorMult),
			F(Transmission), F(EnableSelfShadow), F(SelfShadowStrength), F(SelfShadowExponent), F(SelfShadowScale), F(HairMode), F(pad));
		const auto variation = FIELDS(TerrainVariationSettings, F(enableMeshSupport), F(pad));
		const auto ibl = FIELDS(IBLSettings, F(EnableIBL), F(PreserveFogLuminance), F(UseStaticIBL), F(DALCAmount), F(EnvIBLScale), F(SkyIBLScale),
			F(EnvIBLSaturation), F(SkyIBLSaturation), F(FogAmount), F(DALCMode), F(EnableReflectionFallback), F(ReflectionFallbackDistance),
			F(ENBSkyFalloff), F(pad0), F(pad1), F(pad2));
		const auto translucency = FIELDS(ExtendedTranslucencySettings, F(MaterialModel), F(Reduction), F(Softness), F(Strength));
		const auto linear = FIELDS(LinearLightingSettings, F(isMainOrLoadingMenu), F(diffuseGamma), F(directionalLightMult), F(pointLightMult),
			F(ambientMult), F(glowmapMult), F(effectLightingMult), F(membraneEffectMult), F(bloodEffectMult), F(projectedEffectMult),
			F(deferredEffectMult), F(otherEffectMult), F(particleEffectMult), F(lightSpriteEffectMult), F(fireEffectMult), F(fireEffectCurve),
			F(diffuseCurve), F(diffuseWhiteReflectance), F(pad));
		const auto enb = FIELDS(ENBSettings, F(Enable), F(ColorPow), F(LightSpriteIntensity), F(FireIntensity), F(FireCurve), F(pad0),
			F(CloudsCurve), F(CloudsDesaturation), F(CloudsEdgeIntensity), F(CloudsEdgeMoonMultiplier),
			F(EnableProceduralSun), F(ProceduralSunDiskCos), F(ProceduralSunDiskRadiance), F(ProceduralSunEdgeSoftness),
			F(ProceduralSunHaloCos), F(ProceduralSunHaloIntensity), F(UseProceduralGradientWeights), F(ProceduralGradientWeightCurve),
			F(LightSpriteCurve), F(ProceduralSunHaloFalloff), F(ProceduralSunRadianceLimit), F(pad1), F(ParticleIntensity), F(ParticleLightingInfluence), F(ParticleAmbientInfluence), F(ParticlePointLightingInfluence),
			F(EnableVolumetricRays), F(VolumetricRaysIntensity), F(VolumetricRaysDensity), F(VolumetricRaysSkyColorAmount), F(VolumetricRaysDesaturation), F(VolumetricRaysColorFilter),
			F(EnableCloudsScattering), F(SkyScatteringIntensity), F(SkyScatteringShadowAmount), F(SkyScatteringAmount), F(SkyScatteringColor),
			F(SkyScatteringDustDarkening), F(SkyScatteringDustTint), F(SkyScatteringDustVolume), F(SkyScatteringSunDirection), F(SkyScatteringSunVisibility),
			F(SkyScatteringHorizonRange), F(SkyScatteringAtmosphereThickness), F(SkyScatteringAirGlowIntensity), F(SkyScatteringAirGlowRange),
			F(SkyScatteringSunGlowIntensity), F(SkyScatteringSunGlowRange), F(SkyScatteringMoonGlowAmount), F(SkyScatteringMoonGlowRange),
			F(SkyScatteringSunIntensity), F(CloudsLightingSunIntensity), F(CloudsLightingMoonIntensity), F(EnableCloudsLightingFromMoon),
			F(CalculateCloudsEdgeFromScattering), F(CloudsLightingDesaturation), F(CloudsLightingForwardScattering), F(CloudsLightingDensity),
			F(CloudsColorFilter), F(CloudsIntensity), F(CloudsVertexAlphaBoost), F(CloudsEdgeClamp), F(CloudsEdgeFadePower), F(SunBillboardTan),
			F(MasserBillboardTan), F(SecundaBillboardTan), F(SkyScaleMultiplier), F(SkyScatteringPad0), F(EnableWater), F(WaterWavesAmplitude), F(WaterMuddiness),
			F(WaterSunLightingMultiplier), F(WaterSunSpecularMultiplier), F(WaterFresnelMin), F(WaterFresnelMax), F(WaterFresnelMultiplier),
			F(WaterReflectionAmount), F(WaterPad0), F(WaterPad1), F(WaterPad2), F(StarsCurve), F(StarsIntensity), F(MoonCurve),
			F(EnableAnimatedStars), F(StarsAnimationTime), F(StarsAnimationDensity), F(StarsAnimationIntensity), F(AuroraIntensity),
			F(AuroraCurve), F(FixBlackCrush), F(NightSkyPad0), F(VolumetricFogColorFilter), F(VolumetricFogIntensity), F(VolumetricFogCurve),
			F(VolumetricFogOpacity), F(VolumetricFogShadowAmount), F(VolumetricFogEnableLighting), F(VolumetricRaysSkyColor),
			F(VolumetricFogEnableShadows), F(VolumetricRaysSampleCount), F(GameVolumetricRaysDisableDithering), F(GameVolumetricRaysPad0),
			F(GameVolumetricRaysLightScale), F(GameVolumetricRaysCustomContribution), F(GameVolumetricRaysCustomColor), F(GameVolumetricRaysPad1));
		const auto blending = FIELDS(TerrainBlendingSettings, F(Enabled), F(_padding));
		const auto fog = FIELDS(ExponentialHeightFogSettings, F(enabled), F(useDynamicCubemaps), F(startDistance), F(fogHeight), F(fogHeightFalloff),
			F(fogDensity), F(fogHeight2), F(fogHeightFalloff2), F(fogDensity2), F(directionalInscatteringMultiplier), F(directionalInscatteringAnisotropy),
			F(useSkyIBL), F(inscatteringTint), F(cubemapMipLevel),
			F(sunlightAttenuationAmount), F(respectVanillaFogFade), F(disableVanillaFog), F(fogInscatteringColor), F(originalFogColorAmount),
			F(volumetricFogEnabled), F(volumetricFogStartDistance), F(volumetricFogNearFadeInDistance), F(volumetricFogAlbedo), F(volumetricFogEmissive),
			F(volumetricDirectionalScatteringIntensity), F(volumetricSkyLightingIntensity), F(volumetricFogScatteringDistribution),
			F(volumetricFogExtinctionScale), F(volumetricLocalLightScatteringIntensity), F(volumetricFogNoiseScale), F(volumetricFogNoiseThreshold), F(pad3), F(volumetricFogNoiseVelocity), F(pad0), F(originalFogColorOverride));
		const auto pbr = FIELDS(TruePBRSettings, F(VertexAOStrength), F(EnableMicroShadows), F(MicroShadowStrength), F(pad));
		const auto skin = FIELDS(SkinData, F(skinParams), F(skinParams2), F(skinDetailParams), F(sssParams), F(fuzzParams), F(physicalParams), F(wetParams));
		const auto horizon = FIELDS(ExtendedHorizonSettings, F(farWaterDistance), F(pad));
		const auto physSky = FIELDS(PhysSkyData, F(texDim), F(rcpTexDim), F(frameDim), F(rcpFrameDim), F(zCameraPlanet), F(sunDir),
			F(sunlightColor), F(trMix), F(masserDir), F(apLumMix), F(masserColor), F(apTrMix), F(secundaDir), F(sunDiskCos), F(secundaColor),
			F(enabled), F(directionalLightEnabled), F(vanillaMix), F(zBottom), F(rPlanet), F(rAtmosphere), F(groundAlbedo), F(cloudShadowRemapRange),
			F(aerosolFalloff), F(aerosolPhaseG), F(aerosolScatter), F(halfResApShadow), F(aerosolAbsorption), F(rayleighFalloff),
			F(rayleighScatter), F(ozoneAltitude), F(ozoneThickness), F(ozoneAbsorption), F(enableVanillaClouds), F(cloudRelightMix),
			F(cloudOriginalMix), F(silverLiningMix), F(silverLiningSpread), F(enableVolumetricClouds), F(shadowVolumeRange),
			F(lowestCloudAltitude), F(highestCloudAltitude), F(volCloudScatter), F(volCloudUseSun), F(volCloudAbsorption),
			F(volCloudLowBottom), F(volCloudLowThickness), F(lightSkyStatics), F(skyStaticsBrightness), F(lightningPositionRadius),
			F(lightningEndPosition), F(lightningColorIntensity), F(lightningControl), F(lightningPhotometry), F(lightningPlacement),
			F(lightningChannelEmitter), F(lightningPreparationPositionRadius), F(lightningPreparationControl), F(diskAngularRadius),
			F(dirLightBodyDir), F(dirLightDiskIndex), F(dirLightDisc), F(diskBillboardScale), F(moonDiscRadiance), F(dirLightDiskSinCos));
		const auto atmosphere = FIELDS(ViewAtmosphereSettings, F(enabled), F(nearPixelSize), F(nearSlices), F(middlePixelSize),
			F(middleSlices), F(distantPixelSize), F(distantSlices), F(historyMissSamples), F(nearRange), F(localRange), F(historyWeight),
			F(sampleJitter), F(shadowBias), F(depthDistribution), F(lookupJitter), F(padding));
		const auto rain = FIELDS(RealRainSettings, F(Enable), F(MotionStretch), F(MotionTransparency), F(FallPhase), F(TextureBounds),
			F(TextureRadiusScale), F(RainVisibility), F(ShellVisibility), F(DropVelocity), F(RainRate), F(ShellDensity), F(Storminess),
			F(CurtainChance), F(Gust), F(Wind), F(GustPush), F(WindSwing), F(CameraVelocity), F(MotionHistory), F(SkyUpper), F(SkyHorizon),
			F(CloudColor), F(LightCount), F(CurtainStrength), F(ShellOverlap), F(RainContrast), F(ShellClasses), F(ShellRain),
			F(LightPosition), F(LightColor));
		const auto sun = FIELDS(ProceduralSunSettings, F(enabled), F(sunDiskCos), F(diskIntensity), F(edgeSoftness), F(haloEnabled),
			F(sunHaloCos), F(haloIntensity), F(haloFalloff), F(cloudOcclusionStrength), F(sunQuadModelRadius), F(pad0));
		const auto aurora = FIELDS(ProceduralAuroraSettings, F(FringeColor), F(BodyColor), F(CrownColor), F(Brightness), F(Time), F(Softness),
			F(RayStrength), F(Seed), F(CoronaAmount), F(Enabled), F(pad0), F(Atmosphere), F(CurtainSize), F(CurtainCount), F(BodyDisplayColor),
			F(RibbonMotion), F(CoronaMotion), F(SkyMotion));
		const auto optics = FIELDS(AtmosphericOpticsSettings, F(Crystals), F(Look), F(Time), F(Enabled), F(MoonLight), F(Moons));
#undef FIELDS
#undef F
		struct Block
		{
			UINT slot;
			const char* name;
			std::span<const ABIField> fields;
		};
		const Block blocks[]{
			{ 6, "grassLightingSettings", grass }, { 6, "extendedMaterialSettings", material },
			{ 6, "cubemapCreatorSettings", cube }, { 6, "terraOccSettings", terrain },
			{ 6, "lightLimitFixSettings", lights }, { 6, "wetnessEffectsSettings", wetness },
			{ 6, "skylightingSettings", sky }, { 6, "cloudShadowsSettings", cloud },
			{ 6, "lodBlendingSettings", lod }, { 6, "hairSpecularSettings", hair },
			{ 6, "terrainVariationSettings", variation }, { 6, "iblSettings", ibl },
			{ 6, "extendedTranslucencySettings", translucency }, { 6, "linearLightingSettings", linear },
			{ 6, "enbSettings", enb }, { 6, "terrainBlendingSettings", blending },
			{ 6, "exponentialHeightFogSettings", fog }, { 6, "truePBRSettings", pbr },
			{ 6, "skinData", skin }, { 6, "extendedHorizonSettings", horizon },
			{ 6, "physSkyData", physSky }, { 6, "realRainSettings", rain },
			{ 6, "viewAtmosphereSettings", atmosphere }, { 6, "proceduralSunSettings", sun },
			{ 6, "proceduralAuroraSettings", aurora }, { 6, "atmosphericOpticsSettings", optics }
		};
		D3D11_SHADER_DESC shader{};
		a_reflection->GetDesc(&shader);
		for (const auto& block : blocks) {
			bool found = false;
			for (UINT index = 0; index < shader.BoundResources && !found; ++index) {
				D3D11_SHADER_INPUT_BIND_DESC binding{};
				a_reflection->GetResourceBindingDesc(index, &binding);
				if (binding.Type != D3D_SIT_CBUFFER || binding.BindPoint != block.slot)
					continue;
				auto* buffer = a_reflection->GetConstantBufferByName(binding.Name);
				D3D11_SHADER_BUFFER_DESC desc{};
				buffer->GetDesc(&desc);
				for (UINT member = 0; member < desc.Variables; ++member) {
					auto* variable = buffer->GetVariableByIndex(member);
					D3D11_SHADER_VARIABLE_DESC value{};
					variable->GetDesc(&value);
					const auto name = std::string_view(value.Name);
					if (name != block.name && !name.ends_with(std::string("::") + block.name))
						continue;
					if (const auto error = CheckStructLayout(variable->GetType(), block.fields); !error.empty())
						return std::string(block.name) + "." + error;
					found = true;
					break;
				}
			}
			if (!found)
				return std::string(block.name) + ": missing ABI block";
		}
		return {};
	}
	struct ConstantBufferABI
	{
		const char* name;
		UINT slot;
		std::size_t size;
		std::span<const ABIField> fields;
		const char* structField = nullptr;
		std::span<const ABIField> structLayout{};
	};
	std::string CheckConstantBuffer(ID3D11ShaderReflection* a_reflection, const ConstantBufferABI& a_buffer)
	{
		D3D11_SHADER_INPUT_BIND_DESC binding{};
		D3D11_SHADER_DESC shaderDesc{};
		a_reflection->GetDesc(&shaderDesc);
		bool found = false;
		for (UINT index = 0; index < shaderDesc.BoundResources; ++index) {
			a_reflection->GetResourceBindingDesc(index, &binding);
			if (binding.Type == D3D_SIT_CBUFFER && binding.BindPoint == a_buffer.slot) {
				found = true;
				break;
			}
		}
		if (!found)
			return std::string(a_buffer.name) + ": ABI slot mismatch";
		auto* cb = a_reflection->GetConstantBufferByName(binding.Name);
		D3D11_SHADER_BUFFER_DESC desc{};
		if (FAILED(cb->GetDesc(&desc)) || desc.Size != a_buffer.size || desc.Variables != a_buffer.fields.size())
			return std::string(a_buffer.name) + ": ABI buffer size/member count mismatch";
		for (UINT index = 0; index < desc.Variables; ++index) {
			auto* member = cb->GetVariableByIndex(index);
			D3D11_SHADER_VARIABLE_DESC variable{};
			if (FAILED(member->GetDesc(&variable)))
				return "ABI member reflection failed";
			const auto name = std::string_view(variable.Name);
			const auto field = std::ranges::find_if(a_buffer.fields, [&](const auto& a_field) {
				return name == a_field.name || name.ends_with(std::string("::") + a_field.name);
			});
			if (field == a_buffer.fields.end() || variable.StartOffset != field->offset || variable.Size != field->size)
				return std::string(a_buffer.name) + "." + variable.Name + ": ABI offset/size mismatch";
			if (a_buffer.structField && std::string_view(field->name) == a_buffer.structField) {
				if (const auto layout = CheckStructLayout(member->GetType(), a_buffer.structLayout); !layout.empty())
					return std::string(a_buffer.name) + "." + a_buffer.structField + ": " + layout;
			}
		}
		return {};
	}
	std::string VerifySubstrateABI(const std::filesystem::path& a_root)
	{
		using namespace cs::render;
		const ABIField frame[]{
			ABI(FrameDataCB, CameraView), ABI(FrameDataCB, CameraProj), ABI(FrameDataCB, CameraViewProj),
			ABI(FrameDataCB, CameraViewProjUnjittered), ABI(FrameDataCB, CameraPreviousViewProjUnjittered),
			ABI(FrameDataCB, CameraProjUnjittered), ABI(FrameDataCB, CameraProjUnjitteredInverse),
			ABI(FrameDataCB, CameraViewInverse), ABI(FrameDataCB, CameraViewProjInverse), ABI(FrameDataCB, CameraProjInverse),
			ABI(FrameDataCB, CameraPosAdjust), ABI(FrameDataCB, CameraPreviousPosAdjust), ABI(FrameDataCB, FrameParams),
			ABI(FrameDataCB, DynamicResolutionParams1), ABI(FrameDataCB, DynamicResolutionParams2)
		};
		const ABIField shared[]{
			ABI(SharedDataCB, WaterData), ABI(SharedDataCB, DirLightDirection), ABI(SharedDataCB, DirLightColor),
			ABI(SharedDataCB, SunDirection), ABI(SharedDataCB, SunColor), ABI(SharedDataCB, MasserDirection),
			ABI(SharedDataCB, MasserColor), ABI(SharedDataCB, SecundaDirection), ABI(SharedDataCB, SecundaColor),
			ABI(SharedDataCB, CameraData), ABI(SharedDataCB, BufferDim), ABI(SharedDataCB, Timer),
			ABI(SharedDataCB, FrameCount), ABI(SharedDataCB, FrameCountAlwaysActive), ABI(SharedDataCB, InInterior),
			ABI(SharedDataCB, HasDirectionalShadows), ABI(SharedDataCB, InMapMenu), ABI(SharedDataCB, HideSky),
			ABI(SharedDataCB, MipBias), ABI(SharedDataCB, WaterSystemHeight),
			ABI(SharedDataCB, PostWaterComposite), ABI(SharedDataCB, ResetHistory), ABI(SharedDataCB, TonemapOwner),
			ABI(SharedDataCB, AmbientSHR), ABI(SharedDataCB, AmbientSHG), ABI(SharedDataCB, AmbientSHB), ABI(SharedDataCB, HDRData),
			ABI(SharedDataCB, PreExposure), ABI(SharedDataCB, RcpPreExposure), ABI(SharedDataCB, PreviousPreExposure),
			ABI(SharedDataCB, PreExposureHistoryRatio)
		};
		const ABIField feature[]{
			ABI(SharedFeatureDataCB, grassLightingSettings), ABI(SharedFeatureDataCB, extendedMaterialSettings),
			ABI(SharedFeatureDataCB, cubemapCreatorSettings), ABI(SharedFeatureDataCB, terraOccSettings),
			ABI(SharedFeatureDataCB, lightLimitFixSettings), ABI(SharedFeatureDataCB, wetnessEffectsSettings),
			ABI(SharedFeatureDataCB, skylightingSettings), ABI(SharedFeatureDataCB, cloudShadowsSettings),
			ABI(SharedFeatureDataCB, lodBlendingSettings), ABI(SharedFeatureDataCB, hairSpecularSettings),
			ABI(SharedFeatureDataCB, terrainVariationSettings), ABI(SharedFeatureDataCB, iblSettings),
			ABI(SharedFeatureDataCB, extendedTranslucencySettings), ABI(SharedFeatureDataCB, linearLightingSettings),
			ABI(SharedFeatureDataCB, enbSettings), ABI(SharedFeatureDataCB, terrainBlendingSettings),
			ABI(SharedFeatureDataCB, exponentialHeightFogSettings), ABI(SharedFeatureDataCB, truePBRSettings),
			ABI(SharedFeatureDataCB, skinData), ABI(SharedFeatureDataCB, extendedHorizonSettings),
			ABI(SharedFeatureDataCB, physSkyData), ABI(SharedFeatureDataCB, realRainSettings),
			ABI(SharedFeatureDataCB, viewAtmosphereSettings), ABI(SharedFeatureDataCB, proceduralSunSettings),
			ABI(SharedFeatureDataCB, proceduralAuroraSettings), ABI(SharedFeatureDataCB, atmosphericOpticsSettings)
		};
		const ABIField fo4[]{
			ABI(FO4SharedDataCB, DebugOwner), ABI(FO4SharedDataCB, DebugMode),
			ABI(FO4SharedDataCB, EnabledSSR),
			ABI(FO4SharedDataCB, DeltaTime), ABI(FO4SharedDataCB, DebugParams),
			ABI(FO4SharedDataCB, VanillaPBREnable), ABI(FO4SharedDataCB, VanillaPBREnableGGX),
			ABI(FO4SharedDataCB, VanillaPBRRoughnessMultiplier), ABI(FO4SharedDataCB, VanillaPBRSpecularRoughnessBlend),
			ABI(FO4SharedDataCB, VanillaPBRBaseF0Multiplier), ABI(FO4SharedDataCB, VanillaPBRMinF0),
			ABI(FO4SharedDataCB, VanillaPBRSplitScreen), ABI(FO4SharedDataCB, VanillaPBRSplitPosition),
			ABI(FO4SharedDataCB, VanillaPBREnableEyeSpecialHandling), ABI(FO4SharedDataCB, VanillaPBRSplitMode),
			ABI(FO4SharedDataCB, VanillaPBRLiveEnvironment), ABI(FO4SharedDataCB, ShaderFixesFlags),
			ABI(FO4SharedDataCB, EnabledGrassCollision), ABI(FO4SharedDataCB, VanillaPBRMetalTint), ABI(FO4SharedDataCB, EnabledTruePBR),
			ABI(FO4SharedDataCB, EnabledGrassWind), ABI(FO4SharedDataCB, GrassSwayScale),
			ABI(FO4SharedDataCB, GrassStormTime), ABI(FO4SharedDataCB, GrassStormTimePrevious),
			ABI(FO4SharedDataCB, PostGrade), ABI(FO4SharedDataCB, PostOutput), ABI(FO4SharedDataCB, PostVignette),
			ABI(FO4SharedDataCB, EnabledDynamicCubemaps), ABI(FO4SharedDataCB, EnabledWaterEffects),
			ABI(FO4SharedDataCB, EnabledTerrainVariation), ABI(FO4SharedDataCB, EnabledSkylighting),
			ABI(FO4SharedDataCB, EnabledScreenSpaceGI), ABI(FO4SharedDataCB, EnabledUnifiedWater),
			ABI(FO4SharedDataCB, EnabledScreenSpaceShadows), ABI(FO4SharedDataCB, EnabledVolumetricShadows),
			ABI(FO4SharedDataCB, DirectionalAmbient), ABI(FO4SharedDataCB, EnabledLODBlending),
			ABI(FO4SharedDataCB, EnabledLightLimitFix), ABI(FO4SharedDataCB, pad0),
			ABI(FO4SharedDataCB, WaterNormalMipBias), ABI(FO4SharedDataCB, SunGlareColor),
			ABI(FO4SharedDataCB, SunGlareDirection),
			ABI(FO4SharedDataCB, PresetAmbient), ABI(FO4SharedDataCB, PresetCloudOpacity), ABI(FO4SharedDataCB, PresetSky), ABI(FO4SharedDataCB, PresetDropEnabled),
			ABI(FO4SharedDataCB, PresetLight), ABI(FO4SharedDataCB, PresetFog), ABI(FO4SharedDataCB, PresetFogColor), ABI(FO4SharedDataCB, PresetFogSun),
			ABI(FO4SharedDataCB, PresetSkyTop), ABI(FO4SharedDataCB, PresetSkyBottom), ABI(FO4SharedDataCB, PresetWater),
			ABI(FO4SharedDataCB, PresetDrops), ABI(FO4SharedDataCB, PresetMaterials), ABI(FO4SharedDataCB, PresetReflections),
			ABI(FO4SharedDataCB, PresetPuddles), ABI(FO4SharedDataCB, PresetCaustics), ABI(FO4SharedDataCB, PresetRefraction),
			ABI(FO4SharedDataCB, PresetPower), ABI(FO4SharedDataCB, PresetFlatness), ABI(FO4SharedDataCB, PresetDispersion),
			ABI(FO4SharedDataCB, PresetDisplacement), ABI(FO4SharedDataCB, PresetMotionBlur), ABI(FO4SharedDataCB, PresetSplash),
			ABI(FO4SharedDataCB, PresetDropSamples), ABI(FO4SharedDataCB, PresetDropTexture), ABI(FO4SharedDataCB, PresetWaterSSR),
			ABI(FO4SharedDataCB, PresetSpecular), ABI(FO4SharedDataCB, PresetParallax), ABI(FO4SharedDataCB, PresetVisor),
			ABI(FO4SharedDataCB, PresetFlare), ABI(FO4SharedDataCB, PresetCloudShadows), ABI(FO4SharedDataCB, PresetDropStretch), ABI(FO4SharedDataCB, PresetDropTransparency)
		};
		const ConstantBufferABI buffers[]{
			{ "PerFrame", 4, sizeof(FrameDataCB), frame }, { "SharedData", 5, sizeof(SharedDataCB), shared },
			{ "FeatureData", 6, sizeof(SharedFeatureDataCB), feature }, { "FO4SharedData", 7, sizeof(FO4SharedDataCB), fo4 }
		};
		std::string error;
		auto blob = cs::shader_test::CompileToBlob(ProbeShader(),
			{ { "FO4CS_SUBSTRATE", "1" } }, "ps_5_0", &error, a_root);
		if (!blob)
			return error;
		Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
		if (FAILED(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf()))))
			return "ABI reflection failed";
		for (const auto& buffer : buffers) {
			if (const auto mismatch = CheckConstantBuffer(reflection.Get(), buffer); !mismatch.empty())
				return mismatch;
		}
		for (const char* slot : { "b4", "b7" }) {
			if (cs::shader_test::CompileToBlob(ProbeShader(),
					{ { "FO4CS_SUBSTRATE", "1" }, { "ABI_SLOT_COLLISION", slot } }, "ps_5_0", &error, a_root))
				return std::string("ABI collision accepted at ") + slot;
			if (error.find("slot collision") == std::string::npos && error.find("overlap") == std::string::npos && error.find("cbuffer bank") == std::string::npos)
				return "ABI collision failed for an unrelated reason: " + error;
		}
		const auto use = cs::util::ReflectShaderResources(reflection.Get());
		if (!use)
			return "Cinematic slot reflection failed";
		cs::util::AtomicShaderResourceUse published;
		published.store(*use);
		const auto bound = published.load();
		if (!bound.Binds(kCanonicalDepthSlot) || !bound.Binds(kEffectOutputSlot) || bound.Binds(kDropSceneSlot))
			return "Cinematic slot mask lost or aliased a binding";
		return CheckSubstrateBlocks(reflection.Get());
	}
	std::string VerifySSGIABI(const std::filesystem::path& a_root)
	{
		using Constants = cs::features::ssgi::Constants;
		const ABIField fields[]{
			ABI(Constants, PrevInvViewMat), ABI(Constants, NDCToViewMul), ABI(Constants, NDCToViewAdd),
			ABI(Constants, TexDim), ABI(Constants, RcpTexDim), ABI(Constants, FrameDim), ABI(Constants, RcpFrameDim),
			ABI(Constants, pad0), ABI(Constants, NumSlices), ABI(Constants, NumSteps), ABI(Constants, MinScreenRadius),
			ABI(Constants, AORadius), ABI(Constants, GIRadius), ABI(Constants, EffectRadius), ABI(Constants, Thickness),
			ABI(Constants, DepthFadeRange), ABI(Constants, DepthFadeScaleConst), ABI(Constants, GISaturation),
			ABI(Constants, GIDistanceCompensation), ABI(Constants, GICompensationMaxDist), ABI(Constants, pad1),
			ABI(Constants, AOPower), ABI(Constants, GIStrength), ABI(Constants, DepthDisocclusion), ABI(Constants, NormalDisocclusion),
			ABI(Constants, MaxAccumFrames), ABI(Constants, BlurRadius), ABI(Constants, DistanceNormalisation), ABI(Constants, pad)
		};
		std::string error;
		auto blob = cs::shader_test::CompileToBlob(a_root / "ScreenSpaceGI/gi.cs.hlsl",
			{ { "GI", "1" }, { "GI_SPECULAR", "1" }, { "TEMPORAL_DENOISER", "1" }, { "HALF_RES", "1" } },
			"cs_5_0", &error, a_root);
		if (!blob)
			return error;
		Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
		if (FAILED(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf()))))
			return "SSGI ABI reflection failed";
		D3D11_SHADER_INPUT_BIND_DESC binding{};
		if (FAILED(reflection->GetResourceBindingDescByName("SSGICB", &binding)) || binding.BindPoint != 1)
			return "SSGICB: ABI slot mismatch";
		auto* cb = reflection->GetConstantBufferByName("SSGICB");
		D3D11_SHADER_BUFFER_DESC desc{};
		if (FAILED(cb->GetDesc(&desc)) || desc.Size != sizeof(Constants) || desc.Variables != std::size(fields))
			return "SSGICB: ABI buffer size/member count mismatch";
		for (const auto& field : fields) {
			auto* variable = cb->GetVariableByName(field.name);
			D3D11_SHADER_VARIABLE_DESC value{};
			if (FAILED(variable->GetDesc(&value)) || value.StartOffset != field.offset || value.Size != field.size)
				return std::string("SSGICB.") + field.name + ": ABI offset/size mismatch";
		}
		D3D11_SHADER_TYPE_DESC matrix{};
		if (FAILED(cb->GetVariableByName("PrevInvViewMat")->GetType()->GetDesc(&matrix)) || matrix.Class != D3D_SVC_MATRIX_COLUMNS)
			return "SSGICB.PrevInvViewMat: expected column-major storage";
		using Consumer = cs::features::ssgi::ConsumerCB;
		const ABIField consumerFields[]{
			ABI(Consumer, GIActive), ABI(Consumer, Tiled), ABI(Consumer, Specular), ABI(Consumer, Amount),
			ABI(Consumer, Indirect), ABI(Consumer, Preset), ABI(Consumer, Combined), ABI(Consumer, RejectSelf),
			ABI(Consumer, ComplexAO), ABI(Consumer, SourceMip), ABI(Consumer, FilterRadius), ABI(Consumer, FilterTaps),
			{ "RenderSize", offsetof(Consumer, RenderWidth), sizeof(Consumer::RenderWidth) + sizeof(Consumer::RenderHeight) }
		};
		auto prepare = cs::shader_test::CompileToBlob(a_root / "FO4/ScreenSpaceGI/Prepare.cs.hlsl",
			{ { "GI", "1" } }, "cs_5_0", &error, a_root);
		if (!prepare)
			return error;
		if (FAILED(D3DReflect(prepare->GetBufferPointer(), prepare->GetBufferSize(), IID_PPV_ARGS(reflection.ReleaseAndGetAddressOf()))))
			return "SSGI consumer reflection failed";
		return CheckConstantBuffer(reflection.Get(), { "Consumer", 10, sizeof(Consumer), consumerFields });
	}
	std::string VerifySubsurfaceScatteringABI(const std::filesystem::path& a_root)
	{
		using Constants = cs::features::subsurface_scattering::Constants;
		const ABIField fields[]{
			ABI(Constants, Kernels), ABI(Constants, BaseProfile), ABI(Constants, HumanProfile), ABI(Constants, SSSS_FOVY),
			ABI(Constants, BurleySamples), ABI(Constants, ScatterMode), ABI(Constants, pad),
			ABI(Constants, MeanFreePathBase), ABI(Constants, MeanFreePathHuman), ABI(Constants, DispatchOrigin)
		};
		std::string error;
		auto blob = cs::shader_test::CompileToBlob(a_root / "SubsurfaceScattering/SeparableSSSCS.hlsl",
			{ { "BURLEY", "1" } }, "cs_5_0", &error, a_root);
		if (!blob)
			return error;
		Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
		if (FAILED(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf()))))
			return "Subsurface Scattering ABI reflection failed";
		D3D11_SHADER_INPUT_BIND_DESC binding{};
		if (FAILED(reflection->GetResourceBindingDescByName("PerFrameSSS", &binding)) || binding.BindPoint != 1)
			return "PerFrameSSS: ABI slot mismatch";
		auto* cb = reflection->GetConstantBufferByName("PerFrameSSS");
		D3D11_SHADER_BUFFER_DESC desc{};
		if (FAILED(cb->GetDesc(&desc)) || desc.Size != sizeof(Constants) || desc.Variables != std::size(fields))
			return "PerFrameSSS: ABI buffer size/member count mismatch";
		for (const auto& field : fields) {
			D3D11_SHADER_VARIABLE_DESC value{};
			if (FAILED(cb->GetVariableByName(field.name)->GetDesc(&value)) || value.StartOffset != field.offset || value.Size != field.size)
				return std::string("PerFrameSSS.") + field.name + ": ABI offset/size mismatch";
		}
		return {};
	}
	std::string VerifySkylightingABI(const std::filesystem::path& a_root)
	{
		std::string error;
		auto blob = cs::shader_test::CompileToBlob(a_root / "Skylighting/UpdateProbesCS.hlsl",
			{ { "FO4CS_SUBSTRATE", "1" }, { "SKYLIGHTING_SUN_CASCADES", cs::engine::kSunCascadesDefine } }, "cs_5_0", &error, a_root);
		if (!blob)
			return error;
		Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
		if (FAILED(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf()))))
			return "Skylighting ABI reflection failed";
		D3D11_SHADER_INPUT_BIND_DESC binding{};
		if (FAILED(reflection->GetResourceBindingDescByName("DirectionalShadowLights", &binding)) || binding.BindPoint != 2)
			return "DirectionalShadowLights: ABI slot mismatch";
		if (binding.NumSamples != sizeof(cs::engine::DirectionalShadowLightData<cs::engine::kMaxSunCascades>))
			return "DirectionalShadowLights: ABI structure stride mismatch";
		// The host binds the zenith depth at t4 and the coverage UAV at u4.
		for (const char* name : { "srcZenithDepth", "outCoverage" }) {
			if (FAILED(reflection->GetResourceBindingDescByName(name, &binding)) || binding.BindPoint != 4)
				return std::string(name) + ": ABI slot mismatch";
		}
		return {};
	}
	Microsoft::WRL::ComPtr<ID3D11ShaderReflection> Reflect(const std::filesystem::path& a_root, const std::filesystem::path& a_path, const std::vector<std::pair<const char*, const char*>>& a_defines, const char* a_profile, std::string& a_error, Microsoft::WRL::ComPtr<ID3DBlob>* a_blob = nullptr)
	{
		Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
		if (auto blob = cs::shader_test::CompileToBlob(a_root / a_path, a_defines, a_profile, &a_error, a_root);
			blob && SUCCEEDED(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(reflection.GetAddressOf())))) {
			if (a_blob)
				*a_blob = std::move(blob);
			return reflection;
		}
		if (a_error.empty())
			a_error = "reflection failed";
		a_error = a_path.generic_string() + ": " + a_error;
		return {};
	}
	// Namespace-scoped resources reflect with their qualified name.
	std::optional<D3D11_SHADER_INPUT_BIND_DESC> FindBinding(ID3D11ShaderReflection* a_reflection, std::string_view a_name)
	{
		D3D11_SHADER_DESC shader{};
		a_reflection->GetDesc(&shader);
		for (UINT i = 0; i < shader.BoundResources; ++i) {
			D3D11_SHADER_INPUT_BIND_DESC binding{};
			if (SUCCEEDED(a_reflection->GetResourceBindingDesc(i, &binding)) && std::string_view(binding.Name).ends_with(a_name))
				return binding;
		}
		return std::nullopt;
	}
	UINT BindPoint(ID3D11ShaderReflection* a_reflection, std::string_view a_name)
	{
		const auto binding = FindBinding(a_reflection, a_name);
		return binding ? binding->BindPoint : UINT_MAX;
	}
	struct StructuredBufferABI
	{
		const char* name;
		UINT slot;
		std::size_t stride;
		std::span<const ABIField> element{};
	};
	std::string CheckStructuredBuffer(ID3D11ShaderReflection* a_reflection, const StructuredBufferABI& a_buffer)
	{
		const auto binding = FindBinding(a_reflection, a_buffer.name);
		if (!binding || binding->BindPoint != a_buffer.slot)
			return std::string(a_buffer.name) + ": ABI slot mismatch";
		if (binding->NumSamples != a_buffer.stride)
			return std::string(a_buffer.name) + ": ABI structure stride mismatch";
		if (!a_buffer.element.empty()) {
			auto* element = a_reflection->GetConstantBufferByName(binding->Name)->GetVariableByName("$Element");
			if (auto layout = CheckStructLayout(element->GetType(), a_buffer.element); !layout.empty())
				return std::string(a_buffer.name) + ": " + layout;
		}
		return {};
	}
	std::string VerifyIBLABI(const std::filesystem::path& a_root)
	{
		std::string error;
		// The host binds the cube at t0 and the SH at u0.
		const auto projection = Reflect(a_root, "IBL/DiffuseIBLCS.hlsl", { { "FO4CS_SUBSTRATE", "1" } }, "cs_5_0", error);
		if (!projection)
			return error;
		if (BindPoint(projection.Get(), "EnvTexture") != 0 || BindPoint(projection.Get(), "IBLTexture") != 0 || BindPoint(projection.Get(), "LinearSampler") != 0)
			return "DiffuseIBLCS: ABI slot mismatch";
		return {};
	}
	std::string VerifyVolumetricShadowsABI(const std::filesystem::path& a_root)
	{
		std::string error;
		// Host binds cascades at t0/t1, the map mip at u0, a clamp sampler at s0.
		for (const char* define : { "DOWNSAMPLE_SHADOW_MIP0", "DOWNSAMPLE_SHADOW_MIP1" }) {
			const auto downsample = Reflect(a_root, "VolumetricShadows/DownsampleShadowCS.hlsl", { { define, "1" } }, "cs_5_0", error);
			if (!downsample)
				return error;
			if (BindPoint(downsample.Get(), "InputTexture") != 0 || BindPoint(downsample.Get(), "ESRAMShadow") != 1 ||
				BindPoint(downsample.Get(), "OutputTexture") != 0 || BindPoint(downsample.Get(), "LinearSampler") != 0)
				return "DownsampleShadowCS: ABI slot mismatch";
		}
		for (const char* define : { "BLUR_HORIZONTAL", "BLUR_VERTICAL" }) {
			const auto blur = Reflect(a_root, "VolumetricShadows/BlurShadowCS.hlsl", { { define, "1" } }, "cs_5_0", error);
			if (!blur)
				return error;
			if (BindPoint(blur.Get(), "InputTexture") != 0 || BindPoint(blur.Get(), "OutputTexture") != 0)
				return "BlurShadowCS: ABI slot mismatch";
		}
		Microsoft::WRL::ComPtr<ID3DBlob> consumerBlob;
		const auto consumer = Reflect(a_root, ProbeShader(), { { "FO4CS_SUBSTRATE", "1" }, { "VOLUMETRIC_SHADOWS", "1" } }, "ps_5_0", error, &consumerBlob);
		if (!consumer)
			return error;
		if (BindPoint(consumer.Get(), "VolumetricShadows::SharedShadowMap") != cs::render::kVolumetricShadowsMapSlot ||
			BindPoint(consumer.Get(), "DirectionalShadowLights") != cs::render::kVolumetricShadowsLightsSlot)
			return "consumer: ABI slot mismatch";
		// Injection binds the host sampler only for shaders declaring it by name.
		const auto use = cs::util::ReflectShaderResources(consumerBlob->GetBufferPointer(), consumerBlob->GetBufferSize());
		if (!use || !use->Binds(cs::render::kLinearClampSamplerSlot))
			return "consumer: host sampler not detected by name and slot";
		D3D11_SHADER_INPUT_BIND_DESC lights{};
		if (FAILED(consumer->GetResourceBindingDescByName("DirectionalShadowLights", &lights)) || lights.NumSamples != sizeof(cs::engine::DirectionalShadowLightData<2>))
			return "DirectionalShadowLights: ABI structure stride mismatch";
		return {};
	}
	std::string VerifyLightLimitFixABI(const std::filesystem::path& a_root)
	{
		using cs::features::light_limit_fix::LightData;
		// HLSL names the shadow channel shadowLightIndex.
		const ABIField fields[]{
			ABI(LightData, color), ABI(LightData, fade), ABI(LightData, radius), ABI(LightData, invRadius),
			ABI(LightData, fadeZone), ABI(LightData, sizeBias), ABI(LightData, positionWS), ABI(LightData, roomFlags),
			ABI(LightData, lightFlags), ABIField{ "shadowLightIndex", offsetof(LightData, shadowMaskIndex), sizeof(LightData::shadowMaskIndex) },
			ABI(LightData, localShadowIndex), ABI(LightData, pad1)
		};
		std::string error;
		const auto tiled = Reflect(a_root, "DFTiledLighting.hlsl", { { "DFTILEDLIGHTING_VARIANT", "2" }, { "LIGHT_LIMIT_FIX", "1" }, { "CSHADER", "1" } }, "cs_5_0", error);
		if (!tiled)
			return error;
		if (const auto mismatch = CheckStructuredBuffer(tiled.Get(), { "LightLimitFixLights", 8, sizeof(LightData), fields }); !mismatch.empty())
			return mismatch;
		const auto raster = Reflect(a_root, ProbeShader(), { { "FO4CS_SUBSTRATE", "1" }, { "LIGHT_LIMIT_FIX", "1" } }, "ps_5_0", error);
		if (!raster)
			return error;
		const ABIField drawFields[]{ { "LightLimitFixLight", 0, sizeof(LightData) } };
		if (const auto mismatch = CheckConstantBuffer(raster.Get(), { "LightLimitFixDraw", 11, sizeof(LightData), drawFields, "LightLimitFixLight", fields }); !mismatch.empty())
			return mismatch;
		const auto forward = Reflect(a_root, ProbeShader(), { { "FO4CS_SUBSTRATE", "1" }, { "LIGHT_LIMIT_FIX_FORWARD", "1" } }, "ps_5_0", error);
		if (!forward)
			return error;
		if (const auto mismatch = CheckStructuredBuffer(forward.Get(), { "Cones", 34, sizeof(cs::features::light_limit_fix::ConeData) }); !mismatch.empty())
			return mismatch;
		using cs::features::light_limit_fix::StrictLightDataCB;
		const auto strict = Reflect(a_root, ProbeShader(), { { "FO4CS_SUBSTRATE", "1" }, { "LIGHT_LIMIT_FIX_STRICT", "1" } }, "ps_5_0", error);
		if (!strict)
			return error;
		const ABIField strictFields[]{ { "NumStrictLights", offsetof(StrictLightDataCB, numStrictLights), sizeof(StrictLightDataCB::numStrictLights) },
			{ "RoomIndex", offsetof(StrictLightDataCB, roomIndex), sizeof(StrictLightDataCB::roomIndex) },
			{ "ShadowBitMask", offsetof(StrictLightDataCB, shadowBitMask), sizeof(StrictLightDataCB::shadowBitMask) },
			{ "FirstPerson", offsetof(StrictLightDataCB, firstPerson), sizeof(StrictLightDataCB::firstPerson) },
			{ "WorldEyePosition", offsetof(StrictLightDataCB, worldEyePosition), sizeof(StrictLightDataCB::worldEyePosition) },
			{ "StrictLights", offsetof(StrictLightDataCB, strictLights), sizeof(StrictLightDataCB::strictLights) } };
		if (const auto mismatch = CheckConstantBuffer(strict.Get(), { "StrictLightData", 3, sizeof(StrictLightDataCB), strictFields, "StrictLights", fields }); !mismatch.empty())
			return mismatch;

		const auto descriptor = Reflect(a_root, ProbeShader(), { { "FO4CS_SUBSTRATE", "1" }, { "FORWARD_DRAW_DESCRIPTOR", "1" } }, "ps_5_0", error);
		if (!descriptor)
			return error;
		using cs::render::forward_draw::ForwardDrawCB;
		const ABIField descriptorFields[]{ ABI(ForwardDrawCB, ExtraShaderDescriptor), ABI(ForwardDrawCB, EffectRadius), ABI(ForwardDrawCB, WeatherDrawIndex), ABI(ForwardDrawCB, PerShaderPad) };
		if (const auto mismatch = CheckConstantBuffer(descriptor.Get(), { "PerShader", cs::render::kForwardDrawSlot, sizeof(ForwardDrawCB), descriptorFields }); !mismatch.empty())
			return mismatch;

		using cs::features::light_limit_fix::LightBuildingCB;
		using cs::features::light_limit_fix::LightCullingCB;
		const ABIField building[]{ ABI(LightBuildingCB, LightsNear), ABI(LightBuildingCB, LightsFar),
			ABI(LightBuildingCB, pad0), ABI(LightBuildingCB, ClusterSize) };
		const ABIField culling[]{ ABI(LightCullingCB, LightCount), ABI(LightCullingCB, pad0), ABI(LightCullingCB, ClusterSize) };
		const struct
		{
			const char* file;
			std::span<const ABIField> fields;
			std::size_t size;
		} computes[]{
			{ "LightLimitFix/ClusterBuildingCS.hlsl", building, sizeof(LightBuildingCB) },
			{ "LightLimitFix/ClusterCullingCS.hlsl", culling, sizeof(LightCullingCB) }
		};
		for (const auto& compute : computes) {
			const auto reflection = Reflect(a_root, compute.file, {}, "cs_5_0", error);
			if (!reflection)
				return error;
			if (const auto mismatch = CheckConstantBuffer(reflection.Get(), { "PerFrame", 0, compute.size, compute.fields }); !mismatch.empty())
				return std::string(compute.file) + ": " + mismatch;
		}
		return {};
	}

	std::string VerifyCloudShadowsABI(const std::filesystem::path& a_root)
	{
		std::string error;
		// The host binds the face depth, the cube output and the layer output.
		const auto sky = Reflect(a_root, "Sky.hlsl", { { "BSSKY_PIXEL_SHADER", "1" }, { "PSHADER", "1" }, { "TEX", "1" }, { "CLOUDS", "1" }, { "CLOUD_SHADOWS", "1" } }, "ps_5_0", error);
		if (!sky)
			return error;
		D3D11_SHADER_DESC desc{};
		sky->GetDesc(&desc);
		if (BindPoint(sky.Get(), "TexDepthSampler") != cs::render::kSkyDepthSlot || desc.OutputParameters != 4)
			return "Sky: ABI depth slot or output count mismatch";
		const auto consumer = Reflect(a_root, ProbeShader(), { { "FO4CS_SUBSTRATE", "1" }, { "CLOUD_SHADOWS", "1" } }, "ps_5_0", error);
		if (!consumer)
			return error;
		if (BindPoint(consumer.Get(), "CloudShadows::CloudShadowsTexture") != cs::render::kCloudShadowsSlot)
			return "consumer: ABI slot mismatch";
		return {};
	}
	std::string VerifyVanillaPBRABI(const std::filesystem::path& a_root)
	{
		namespace vpbr = cs::features::vanilla_pbr;
		std::string error;
		// The host binds the LOD table and profiles the authored cubes.
		const auto composite = Reflect(a_root, "DFComposite.hlsl", { { "FO4CS_SUBSTRATE", "1" }, { "BSDFCOMPOSITE_PS_AMBIENT_IBL_CB47_FAMILY", "1" }, { "VANILLA_PBR", "1" }, { "DYNAMIC_CUBEMAPS", "1" } }, "ps_5_0", error);
		if (!composite)
			return error;
		if (BindPoint(composite.Get(), "VanillaPBR::EnvmapTableTexture") != cs::render::kVanillaPbrEnvmapTableSlot ||
			BindPoint(composite.Get(), "g_tIblProbeCube") != cs::render::kVanillaPbrAuthoredCubeSlot ||
			BindPoint(composite.Get(), "FO4GBufferViews::Albedo") != cs::render::kGBufferViewSlot ||
			BindPoint(composite.Get(), "FO4GBufferViews::Environment") != cs::render::kGBufferEnvironmentSlot)
			return "DFComposite: ABI slot mismatch";
		// Direct light reads the table and the G-buffer views the host binds.
		const auto tiled = Reflect(a_root, "DFTiledLighting.hlsl", { { "FO4CS_SUBSTRATE", "1" }, { "DFTILEDLIGHTING_VARIANT", "1" }, { "VANILLA_PBR", "1" }, { "CSHADER", "1" } }, "cs_5_0", error);
		if (!tiled)
			return error;
		if (BindPoint(tiled.Get(), "VanillaPBR::EnvmapTableTexture") != cs::render::kVanillaPbrEnvmapTableSlot ||
			BindPoint(tiled.Get(), "FO4GBufferViews::Albedo") != cs::render::kGBufferViewSlot ||
			BindPoint(tiled.Get(), "FO4GBufferViews::Environment") != cs::render::kGBufferEnvironmentSlot)
			return "DFTiledLighting: ABI slot mismatch";
		const auto detail = Reflect(a_root, "FO4/VanillaPBR/BlurDetailCS.hlsl", vpbr::kBlurMatchShaderDefines, "cs_5_0", error);
		if (!detail)
			return error;
		const ABIField jobs[]{ ABI(vpbr::BlurDetailCB, Jobs) };
		if (const auto mismatch = CheckConstantBuffer(detail.Get(), { "DetailCB", 0, sizeof(vpbr::BlurDetailCB), jobs }); !mismatch.empty())
			return "BlurDetailCS: " + mismatch;
		const auto match = Reflect(a_root, "FO4/VanillaPBR/BlurMatchCS.hlsl", vpbr::kBlurMatchShaderDefines, "cs_5_0", error);
		if (!match)
			return error;
		const ABIField fields[]{ ABI(vpbr::BlurMatchCB, LiveTarget), ABI(vpbr::BlurMatchCB, LiveMips), ABI(vpbr::BlurMatchCB, AuthoredMips),
			ABI(vpbr::BlurMatchCB, SlotCount), ABI(vpbr::BlurMatchCB, SlotReady), ABI(vpbr::BlurMatchCB, MatchPad) };
		if (const auto mismatch = CheckConstantBuffer(match.Get(), { "MatchCB", 0, sizeof(vpbr::BlurMatchCB), fields }); !mismatch.empty())
			return "BlurMatchCS: " + mismatch;
		return {};
	}

	std::string VerifyGrassWindABI(const std::filesystem::path& a_root)
	{
		using Constants = cs::features::wind::GrassWindCB;
		std::string error;
		const auto grass = Reflect(a_root, "DFPrepass.hlsl",
			{ { "BSDFPREPASS_VS_SOURCE", "1" }, { "GRASS", "1" }, { "VC", "1" }, { "GRASS_WIND", "1" }, { "FO4CS_SUBSTRATE", "1" } }, "vs_5_0", error);
		if (!grass)
			return error;
		const ABIField fields[]{ ABI(Constants, Gust), ABI(Constants, Flutter), ABI(Constants, FlutterPhase), ABI(Constants, FlutterPrevPhase),
			ABI(Constants, FrontParams), ABI(Constants, RippleScale), ABI(Constants, GustTable), ABI(Constants, StormWave),
			ABI(Constants, StormVariation), ABI(Constants, GustPrevSeconds), ABI(Constants, GrassWindPad1) };
		return CheckConstantBuffer(grass.Get(), { "GrassWindParams", cs::render::kGrassWindSlot, sizeof(Constants), fields });
	}
	std::string VerifyPrepassLaneABI(const std::filesystem::path& a_root)
	{
		std::string error;
		const auto lane = Reflect(a_root, "DFPrepass.hlsl", { { "BSDFPREPASS_PS_SOURCE", "1" } }, "ps_5_0", error);
		if (!lane)
			return error;
		const auto landscape = Reflect(a_root, "DFPrepass.hlsl", { { "BSDFPREPASS_PS_SOURCE", "1" }, { "LANDSCAPE", "1" } }, "ps_5_0", error);
		if (!landscape)
			return error;
		const auto variable = [](ID3D11ShaderReflection* a_reflection, const char* a_name, D3D11_SHADER_VARIABLE_DESC& a_desc, D3D11_SHADER_TYPE_DESC& a_type) {
			auto* cb = a_reflection->GetConstantBufferByName("PerCall_CB2");
			auto* member = cb ? cb->GetVariableByName(a_name) : nullptr;
			return member && SUCCEEDED(member->GetDesc(&a_desc)) && SUCCEEDED(member->GetType()->GetDesc(&a_type));
		};
		D3D11_SHADER_VARIABLE_DESC laneVariable{}, reflect{}, spec{};
		D3D11_SHADER_TYPE_DESC laneType{}, reflectType{}, specType{};
		if (!variable(lane.Get(), "PrepassFeatureLane", laneVariable, laneType) ||
			!variable(landscape.Get(), "WetnessControl_Reflect", reflect, reflectType) ||
			!variable(landscape.Get(), "WetnessControl_Spec", spec, specType))
			return "PerCall_CB2 is missing the lane or its landscape neighbors";
		using cs::engine::PrepassLanePayload;
		if (laneType.Type != D3D_SVT_UINT || laneType.Rows != 1 || laneType.Columns != 4 || laneVariable.Size != sizeof(PrepassLanePayload))
			return "PrepassFeatureLane is not a uint4";
		if (laneVariable.StartOffset != reflect.StartOffset || laneVariable.StartOffset + sizeof(PrepassLanePayload) != spec.StartOffset)
			return "PrepassFeatureLane is not the register directly before WetnessControl_Spec";
		return {};
	}
#undef ABI
}

std::string VerifyShaderABI(const std::filesystem::path& a_root)
{
	if (!cs::features::effects::kCloudDefines.RequiresShaderGraphicsPair(cs::engine::ShaderInjectionTarget::kBsSky) ||
		!cs::features::effects::kMaterialDefines.RequiresShaderGraphicsPair(cs::engine::ShaderInjectionTarget::kEffect))
		return "Effects11 requires the vertex and pixel stages for the sky gradient and particle motion.";
	if (auto error = VerifySubstrateABI(a_root); !error.empty())
		return "substrate ABI: " + error;
	if (auto error = VerifySSGIABI(a_root); !error.empty())
		return "SSGI ABI: " + error;
	if (auto error = VerifySubsurfaceScatteringABI(a_root); !error.empty())
		return "Subsurface Scattering ABI: " + error;
	if (auto error = VerifyLightLimitFixABI(a_root); !error.empty())
		return "Light Limit Fix ABI: " + error;
	if (auto error = VerifySkylightingABI(a_root); !error.empty())
		return "Skylighting ABI: " + error;
	if (auto error = VerifyIBLABI(a_root); !error.empty())
		return "IBL ABI: " + error;
	if (auto error = VerifyVolumetricShadowsABI(a_root); !error.empty())
		return "Volumetric Shadows ABI: " + error;
	if (auto error = VerifyCloudShadowsABI(a_root); !error.empty())
		return "Cloud Shadows ABI: " + error;
	if (auto error = VerifyVanillaPBRABI(a_root); !error.empty())
		return "Vanilla PBR ABI: " + error;
	if (auto error = VerifyPrepassLaneABI(a_root); !error.empty())
		return "Prepass lane ABI: " + error;
	if (auto error = VerifyGrassWindABI(a_root); !error.empty())
		return "Grass wind ABI: " + error;
	return {};
}
