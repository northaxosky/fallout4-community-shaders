#ifndef FO4_VANILLA_PBR_HLSLI
#define FO4_VANILLA_PBR_HLSLI

#include "Common/BRDF.hlsli"
#include "Common/Color.hlsli"
#include "Common/Shading.hlsli"
#include "FO4/FO4ShaderData.hlsli"
#include "FO4/GBufferViews.hlsli"

namespace VanillaPBR
{
	// FO4: a row per authored slot: matched live LOD per mip, then RowTail.
	Texture2D<float> EnvmapTableTexture : register(t42);

	static const float DielectricF0 = 0.04;

	bool UseGGX(float2 pixelPosition)
	{
		return FO4SharedData::VanillaPBREnable != 0 &&
		       FO4SharedData::VanillaPBREnableGGX != 0 &&
		       (FO4SharedData::VanillaPBRSplitScreen == 0 ||
				   FO4SharedData::VanillaPBRSplitMode == 1 ||
				   pixelPosition.x >= FO4SharedData::VanillaPBRSplitPosition * SharedData::BufferDim.x * FrameBuffer::DynamicResolutionParams1.x);
	}

	bool IsEligible(float materialClass)
	{
		float materialId = materialClass * 255.0;
		return abs(materialId - 255.0) < 0.25 || abs(materialId - 254.0) < 0.25;
	}

	bool IsEye(float materialClass)
	{
		return abs(materialClass * 255.0 - 254.0) < 0.25;
	}

	bool UseEyeSpecialHandling(float materialClass)
	{
		return IsEye(materialClass) && FO4SharedData::VanillaPBREnableEyeSpecialHandling != 0;
	}

	// One gate for the live cube; false keeps the pixel stock.
	bool UseLiveEnvironment(float2 pixelPosition, float materialClass, bool hasEnvmap)
	{
		return hasEnvmap && !UseEyeSpecialHandling(materialClass) &&
		       FO4SharedData::VanillaPBREnable != 0 &&
		       FO4SharedData::VanillaPBRLiveEnvironment != 0 &&
		       (FO4SharedData::VanillaPBRSplitScreen == 0 ||
				   FO4SharedData::VanillaPBRSplitMode == 0 ||
				   pixelPosition.x >= FO4SharedData::VanillaPBRSplitPosition * SharedData::BufferDim.x * FrameBuffer::DynamicResolutionParams1.x);
	}

	float Exponent(float gloss, bool directional, float wetness)
	{
		float exponent = exp2(10.0 * gloss + 1.0);
		if (directional) {
			float q = 1.0 - pow(1.0 - saturate(wetness), 5.0);
			exponent *= 1.0 - 0.98 * q;
		}
		return exponent;
	}

	float Roughness(float gloss, bool directional, float wetness, float materialClass)
	{
		[branch] if (UseEyeSpecialHandling(materialClass)) return clamp(0.1 * FO4SharedData::VanillaPBRRoughnessMultiplier, 0.04, 1.0);
		float rShininess = pow(2.0 / (Exponent(gloss, directional, wetness) + 2.0), 0.25);
		float rSpecular = (1.0 - gloss) * (1.0 - gloss);
		return clamp(lerp(rShininess, rSpecular, FO4SharedData::VanillaPBRSpecularRoughnessBlend * (1.0 - gloss)) *
						 FO4SharedData::VanillaPBRRoughnessMultiplier,
			0.04, 1.0);
	}

	// FO4: the specular intensity is the authored reflectance at normal incidence.
	float F0(float intensity, float minF0)
	{
		return saturate(max(minF0, intensity * FO4SharedData::VanillaPBRBaseF0Multiplier));
	}

	// Authored envmap average: last mip at the six face centers.
	float3 NativeProbeAverage(TextureCubeArray<float4> probe, SamplerState probeSampler, float slice)
	{
		float3 sum = probe.SampleLevel(probeSampler, float4(1.0, 0.0, 0.0, slice), 15.0).xyz +
		             probe.SampleLevel(probeSampler, float4(-1.0, 0.0, 0.0, slice), 15.0).xyz +
		             probe.SampleLevel(probeSampler, float4(0.0, 1.0, 0.0, slice), 15.0).xyz +
		             probe.SampleLevel(probeSampler, float4(0.0, -1.0, 0.0, slice), 15.0).xyz +
		             probe.SampleLevel(probeSampler, float4(0.0, 0.0, 1.0, slice), 15.0).xyz +
		             probe.SampleLevel(probeSampler, float4(0.0, 0.0, -1.0, slice), 15.0).xyz;
		return sum / 6.0;
	}

	// FO4: warm saturated envmaps author metal tint; others keep the material's.
	float3 AuthoredHue(float3 probeAverage, float3 materialHue)
	{
		float luminance = max(Color::RGBToLuminance(probeAverage), 1e-4);
		float peak = max(probeAverage.r, max(probeAverage.g, probeAverage.b));
		float saturation = (peak - min(probeAverage.r, min(probeAverage.g, probeAverage.b))) / max(peak, 1e-4);
		float tint = probeAverage.r >= probeAverage.b ? saturate((saturation - 0.4) / 0.3) : 0.0;
		return lerp(materialHue, probeAverage / luminance, tint);
	}

	// Rows end in the authored average RGB, then the live luminance.
	float RowTail(int slot, int column)
	{
		uint tableWidth, tableHeight;
		EnvmapTableTexture.GetDimensions(tableWidth, tableHeight);
		return EnvmapTableTexture.Load(int3(int(tableWidth) - 4 + column, slot, 0));
	}

	// An unbound or unready table, or a slot past it, reads zero.
	float3 AuthoredAverage(int slot)
	{
		return float3(RowTail(slot, 0), RowTail(slot, 1), RowTail(slot, 2));
	}

	float LiveLuminance(int slot)
	{
		return RowTail(slot, 3);
	}

	// The composite's envmap weight at full gloss; MRT2.z packs the scale.
	float EnvironmentWeight(float4 material, float4 environment)
	{
		return 150.0 * environment.z * environment.z * material.y;
	}

	// FO4: the metalness whose diffuse and F0 match vanilla's diffuse and envmap.
	float Metalness(int2 texel, float3 albedo, float3 probeAverage)
	{
		float4 material = FO4GBufferViews::Material.Load(int3(texel, 0));
		float4 environment = FO4GBufferViews::Environment.Load(int3(texel, 0));
		if (!IsEligible(material.w) || IsEye(material.w) || FO4GBufferViews::IsWaterReflection(environment.x))
			return 0.0;
		float reflected = EnvironmentWeight(material, environment) * Color::RGBToLuminance(probeAverage);
		if (reflected <= DielectricF0)
			return 0.0;
		float b = Color::RGBToLuminance(albedo) + reflected - 2.0 * DielectricF0;
		float metalness = (sqrt(b * b + 4.0 * DielectricF0 * (reflected - DielectricF0)) - b) / (2.0 * DielectricF0);
		// Paint and plastic solve low but nonzero; the cutoff keeps them neutral.
		return smoothstep(0.1, 0.5, metalness);
	}

	float3 MetalHue(int2 texel, float3 probeAverage)
	{
		float3 albedo = FO4GBufferViews::Albedo.Load(int3(texel, 0)).xyz;
		// True PBR's F0 blend; the offset keeps black albedo neutral.
		float3 f0 = lerp(DielectricF0, albedo + 0.01, Metalness(texel, albedo, probeAverage));
		return AuthoredHue(probeAverage, lerp(1.0, f0 / Color::RGBToLuminance(f0), FO4SharedData::VanillaPBRMetalTint));
	}

	struct Reflection
	{
		float3 hue;
		float water;
	};

	// FO4: direct light reads the hue and water of the composite's reflection.
	Reflection LoadReflection(int2 texel)
	{
		float4 environment = FO4GBufferViews::Environment.Load(int3(texel, 0));
		Reflection reflection = { 1.0.xxx, 0.0 };
		float slotId = environment.y * 255.0;
		[branch] if (slotId >= 0.5)
			reflection.hue = MetalHue(texel, AuthoredAverage(int(round(slotId)) - 1));
		// The mark starts at the first trace of water; its strength ramps it in.
		[branch] if (FO4GBufferViews::IsWaterReflection(environment.x))
			reflection.water = saturate(EnvironmentWeight(FO4GBufferViews::Material.Load(int3(texel, 0)), environment) / 0.1);
		return reflection;
	}

	float3 Evaluate(float3 N, float3 V, float3 L, float gloss, float intensity,
		bool directional, float wetness, float materialClass, Reflection reflection)
	{
		float3 halfVector = L + V;
		halfVector *= rsqrt(max(dot(halfVector, halfVector), 1e-12));
		float NdotL = saturate(dot(N, L));
		float NdotV = saturate(dot(N, V));
		float NdotH = saturate(dot(N, halfVector));
		float VdotH = saturate(dot(V, halfVector));
		if (NdotL <= 0.0 || NdotV <= 0.0)
			return 0.0;
		float roughness = Roughness(gloss, directional, wetness, materialClass);
		// FO4: ineligible classes keep the intensity-masked lobe at base F0.
		bool masked = !IsEligible(materialClass);
		// Special-handled eyes are always wet.
		float water = UseEyeSpecialHandling(materialClass) ? 1.0 : max(saturate(wetness), reflection.water);
		float minF0 = max(FO4SharedData::VanillaPBRMinF0, FO4GBufferViews::WaterF0 * water);
		float3 f0 = UseEyeSpecialHandling(materialClass) ? 0.027 :
		            masked                               ? saturate(FO4SharedData::VanillaPBRBaseF0Multiplier) :
		            IsEye(materialClass)                 ? F0(intensity, minF0) :
		                                                   saturate(F0(intensity, minF0) * reflection.hue);
		// FO4: intensity masks stock's Fresnel; only water glares past it.
		float3 f90 = masked ? 1.0 : lerp(max(f0, intensity), 1.0, water);
		float3 specular = BRDF::D_GGX(roughness, NdotH) *
		                  BRDF::Vis_SmithJointApprox(roughness, NdotV, NdotL) *
		                  BRDF::F_Schlick(f0, f90, VdotH) * BRDF::GGXEnergyCompensation(roughness, NdotV, f0);
		if (masked)
			specular *= intensity;
		// FO4: stock's specMag cap is 15 x intensity, 75 x its F0; minF0 floors F0.
		float ceiling = masked ? 15.0 * intensity : 75.0 * max(0.2 * intensity, minF0);
		// FO4: scale the whole lobe so tinted metal keeps its hue.
		float peak = max3(specular);
		if (peak > ceiling)
			specular *= ceiling / peak;
		// FO4: native specular accumulation is not divided by three.
		return specular * (NdotL * Math::PI);
	}

#ifdef VANILLA_PBR_FULLSCREEN_DEBUG
	bool IsDebugViewActive()
	{
		return FO4SharedData::DebugOwner == FullscreenDebugOwner::VanillaPBR && FO4SharedData::DebugMode != 0;
	}
#endif
}
#endif
