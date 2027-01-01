#ifndef FO4_SHARED_DATA_HLSLI
#define FO4_SHARED_DATA_HLSLI

#include "FO4/DebugViewOwners.h"
#include "FO4/ShaderFixesFlags.h"

namespace FO4SharedData
{
	cbuffer FO4SharedData : register(b7)
	{
		uint DebugOwner;
		uint DebugMode;
		uint EnabledSSR;
		float DeltaTime;
		float4 DebugParams;
		uint EnabledDynamicCubemaps;
		uint EnabledWaterEffects;
		uint EnabledTerrainVariation;
		uint EnabledSkylighting;
		uint EnabledScreenSpaceGI;
		uint EnabledUnifiedWater;
		uint EnabledScreenSpaceShadows;
		uint EnabledVolumetricShadows;
		float4 DirectionalAmbient[3];
		uint EnabledLODBlending;
		uint EnabledLightLimitFix;
		uint pad0;
		float WaterNormalMipBias;
		float4 SunGlareColor;
		uint VanillaPBREnable;
		uint VanillaPBREnableGGX;
		float VanillaPBRRoughnessMultiplier;
		float VanillaPBRSpecularRoughnessBlend;
		float VanillaPBRBaseF0Multiplier;
		float VanillaPBRMinF0;
		uint VanillaPBRSplitScreen;
		float VanillaPBRSplitPosition;
		uint VanillaPBREnableEyeSpecialHandling;
		uint VanillaPBRSplitMode;
		uint VanillaPBRLiveEnvironment;
		uint ShaderFixesFlags;
		uint EnabledGrassCollision;
		float VanillaPBRMetalTint;
		uint EnabledTruePBR;
		uint EnabledGrassWind;
		float GrassSwayScale;
		float GrassStormTime;
		float GrassStormTimePrevious;
		float4 SunGlareDirection;
		float PresetAmbient;
		float PresetCloudOpacity;
		uint PresetSky;
		uint PresetDropEnabled;
		float4 PostGrade;       // exposure scale, bloom scale, contrast, pivot
		float4 PostOutput;      // saturation, output gamma, GT7, game tint
		float4 PostVignette;    // focal length, height / squeezed width, power, reserved
		float4 PresetLight;     // point curve, desaturation, intensity, Y- ambient desaturation
		float4 PresetFog;       // amount, power, distance fade, vertical fade
		float4 PresetFogColor;  // distance, vertical, sun intensity, sun desaturation
		float4 PresetFogSun;    // sun tint, reserved
		float4 PresetSkyTop;
		float4 PresetSkyBottom;
		float4 PresetWater;
		float3 PresetDrops;
		uint PresetMaterials;
		int PresetReflections;
		uint PresetPuddles;
		float PresetCaustics;
		float PresetRefraction;
		float PresetPower;
		float PresetFlatness;
		float PresetDispersion;
		int PresetDisplacement;
		float PresetMotionBlur;
		float PresetSplash;
		uint PresetDropSamples;
		uint PresetDropTexture;
		uint PresetWaterSSR;
		float PresetSpecular;
		int PresetParallax;
		float PresetVisor;
		float PresetFlare;
		uint PresetCloudShadows;
		float PresetDropStretch;
		float PresetDropTransparency;
	};
#if defined(FO4CS_SUBSTRATE) && (defined(TERRAIN_SHADOWS_FULLSCREEN_DEBUG) || defined(WATER_EFFECTS_FULLSCREEN_DEBUG) || defined(SKYLIGHTING_FULLSCREEN_DEBUG))
	Texture2D<float4> DebugTexture : register(t61);
#endif
}
#endif
