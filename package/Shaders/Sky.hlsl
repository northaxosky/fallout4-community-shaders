// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 northaxosky
#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_CLOUDS) && defined(DITHER) && !defined(TEX)
#	define EFFECTS11_SKY_GRADIENT
#endif

#ifdef BSSKY_VERTEX_SHADER
// Empty-string selectors are presence-only.
#	ifdef TEX
#		define HAS_TEXCOORD
#	endif
#	ifdef HORIZFADE
#		ifndef HAS_TEXCOORD
#			define HAS_TEXCOORD
#		endif
#	endif

struct VS_INPUT
{
	float4 Position: POSITION0;
#	ifdef HAS_TEXCOORD
	float2 TexCoord: TEXCOORD0;
#	endif
	float4 Color: COLOR0;
};

struct VS_OUTPUT
{
	float4 Position: SV_POSITION;
#	ifdef HAS_TEXCOORD
	float2 TexCoord: TEXCOORD0;
#	endif
#	ifdef TEXLERP
	float2 TexCoord1: TEXCOORD1;
#	endif
#	ifdef HORIZFADE
	float TexCoord2: TEXCOORD2;
#	endif
#	ifndef OCCLUSION
	float4 Color: COLOR0;
	float4 WorldPosition: POSITION0;
	float4 PreviousWorldPosition: POSITION1;
#	endif
#	ifdef EFFECTS11_SKY_GRADIENT
	nointerpolation float3 SkyBlendColor0: TEXCOORD3;
	nointerpolation float3 SkyBlendColor2: TEXCOORD4;
#	endif
};

cbuffer PerGeometry : register(b2)
{
	row_major float4x4 WorldViewProj;
#	ifndef OCCLUSION
	row_major float3x4 World;
#		ifdef HORIZFADE
	float4 EyePosition;
#		endif
#		ifdef CLOUDS
	float4 BlendColor[3];
	float2 TexCoordOff;
#		elif defined(MOONMASK)
	float4 World_row3[3];
	float2 World_row6;
#		else
	float4 BlendColor[3];
	float2 BlendColor_row3;
#		endif
	row_major float3x4 PreviousWorld;
#	endif
};

#	if defined(SHADER_FIXES) && defined(DITHER) && defined(TEX)
#		include "Common/FlareOcclusion.hlsli"
#		include "FO4/FO4ShaderData.hlsli"
#		include "FO4/Permutation.hlsli"

// Sky fraction near the sun; the vanilla query sees gaps between ridges.
float GetSunGlareVisibility()
{
	// FO4: depth is the world view's; InWorld stands in for !InReflection.
	if (!(Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld))
		return 1.0;

	float4 sunPositionCS = mul(FrameBuffer::CameraViewProj, float4(SharedData::SunDirection.xyz, 0.0));
	if (sunPositionCS.w <= 0.0)
		return 1.0;

	float2 sunUV = sunPositionCS.xy / sunPositionCS.w * float2(0.5, -0.5) + 0.5;
	uint visibleSamples = 0;
	[unroll] for (uint i = 0; i < FlareOcclusion::SampleCount; i++)
	{
		float2 sampleUV = sunUV + FlareOcclusion::GetSampleOffset(i);
		visibleSamples += FrameBuffer::IsOutsideFrame(sampleUV) || SharedData::GetDepth(sampleUV) >= 1.0;
	}
	return FlareOcclusion::GetVisibility(visibleSamples);
}
#	endif

VS_OUTPUT main(VS_INPUT input)
{
	VS_OUTPUT vsout;

	float4 inputPosition = float4(input.Position.xyz, 1.0);
	float4 viewPosition = mul(WorldViewProj, inputPosition);
	vsout.Position.xy = viewPosition.xy;
	vsout.Position.zw = viewPosition.ww;

#	ifdef HAS_TEXCOORD
#		ifdef CLOUDS
	vsout.TexCoord = input.TexCoord + TexCoordOff;
#		else
	vsout.TexCoord = input.TexCoord;
#		endif
#	endif

#	ifdef TEXLERP
	vsout.TexCoord1 = input.TexCoord + TexCoordOff;
#	endif

#	ifndef OCCLUSION
	float3 worldPosition = mul(World, inputPosition);

#		ifdef HORIZFADE
	vsout.TexCoord2 = saturate((worldPosition.z - EyePosition.z) / 17.0);
#		endif

#		ifdef MOONMASK
	vsout.Color = 1.0;
#		else
#			ifdef HORIZFADE
	vsout.Color = BlendColor[0];
#			else
	float4 skyColor = input.Color.xxxw * BlendColor[0];
	skyColor.xyz += BlendColor[1].xyz * input.Color.y;
	skyColor.xyz += BlendColor[2].xyz * input.Color.z;
	vsout.Color = BlendColor[0] * 0.000001 + skyColor;
#				ifdef EFFECTS11_SKY_GRADIENT
	// FO4: the sky colour hook has already graded the horizon and zenith.
	vsout.SkyBlendColor0 = BlendColor[0].rgb;
	vsout.SkyBlendColor2 = BlendColor[2].rgb;
#				endif
#				if defined(SHADER_FIXES) && defined(DITHER) && defined(TEX)
	// FO4: the glare PS writes alpha 1, so the visibility scales the color.
	vsout.Color.xyz *= GetSunGlareVisibility();
#				endif
#			endif
#		endif

	vsout.WorldPosition = float4(worldPosition, 1.0);
	vsout.PreviousWorldPosition = float4(mul(PreviousWorld, inputPosition), 1.0);
#	endif

	return vsout;
}
#endif

#ifdef BSSKY_PIXEL_SHADER
#	include "FO4/FO4ShaderData.hlsli"
#	ifdef FO4CS_SUBSTRATE
#		include "Common/Random.hlsli"
#	endif
#	if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_CLOUDS)
#		if defined(HORIZFADE) || (defined(TEX) && !defined(DITHER) && !defined(CLOUDS) && !defined(MOONMASK))
#			define EFFECTS11_CELESTIAL_EXTINCTION
#		endif
#		if defined(CLOUDS) || defined(EFFECTS11_CELESTIAL_EXTINCTION) || defined(EFFECTS11_SKY_GRADIENT)
#			include "Effects11/SkyScattering.hlsli"
#		endif
#		if defined(TEX) && !defined(MOONMASK) && !defined(DITHER)
#			include "Effects11/ProceduralSun.hlsli"
#			if defined(CLOUDS)
#				define EFFECTS11_CLOUD_SUN
#			else
#				define EFFECTS11_PROCEDURAL_SUN
#			endif
#		endif
#	endif
#	if defined(HDR_OUTPUT) || defined(EFFECTS11_PROCEDURAL_SUN) || defined(EFFECTS11_CLOUD_SUN)
#		include "Common/Color.hlsli"
#		include "FO4/Permutation.hlsli"
#	endif
#	ifdef HDR_OUTPUT
#		include "HDRDisplay/HDRSun.hlsli"
#	endif
#	if defined(CLOUD_SHADOWS) && (defined(EFFECTS11_PROCEDURAL_SUN) || defined(EFFECTS11_CLOUD_SUN))
#		include "CloudShadows/CloudShadows.hlsli"
#	endif

float2 DitherTexel(float2 position)
{
#	ifdef FO4CS_SUBSTRATE
	// FO4: whole-texel jitter lets temporal upscalers resolve the tile.
	return position + Random::TemporalTileOffset(SharedData::FrameCount, 8.0);
#	else
	return position;
#	endif
}

cbuffer PerFrame : register(b12)
{
	row_major float4x4 WorldToView;
	row_major float4x4 ViewToClip;
	row_major float4x4 WorldToClip;
	row_major float4x4 ViewToWorld;
	row_major float4x4 ClipToWorld;
	row_major float4x4 ClipToView;
	row_major float4x4 FirstPersonClipToView;
	float4 HairSpecularScaleAndPower;
	float4 HairSpecularShift;
	float4 WorldWetnessAndRainTransition;
	row_major float4x4 PreviousWorldToClip;
	float4 PosAdjust;
	float4 PreviousPosAdjust;
	row_major float4x4 UnjitteredWorldToClip;
};

cbuffer PerTechnique : register(b2)
{
	float4 PParams[1];  // Sky technique parameters.
};

SamplerState sampler0 : register(s0);
SamplerState sampler1 : register(s1);
SamplerState sampler2 : register(s2);

Texture2D<float4> texture0 : register(t0);
Texture2D<float4> texture1 : register(t1);
Texture2D<float4> texture2 : register(t2);

struct PS_OUTPUT
{
	float4 color: SV_Target0;
	float4 motion: SV_Target1;
#	if defined(CLOUD_SHADOWS) && defined(CLOUDS)
	// FO4: RT0 color, RT1 motion; upstream sits after its normal target.
	float4 cloudShadows: SV_Target2;
	float4 cloudLayer: SV_Target3;
#	endif
};

#	if defined(CLOUD_SHADOWS) && defined(CLOUDS)
Texture2D<float> TexDepthSampler : register(t17);

void WriteCloudShadows(inout PS_OUTPUT output, float4 position)
{
	// A broadcast alpha would square coverage under SRC_ALPHA blending.
	// FO4: no alphaTransmittance, the cloud alpha is the coverage.
	output.cloudShadows = float4(1.0, 1.0, 1.0, output.color.w);
	// Debug view: the blend factor colors this broadcast alpha.
	output.cloudLayer = output.color.w;

	// Keep sun behind scene depth to prevent halo leaks through geometry.
	float depth = TexDepthSampler.Load(int3(position.xy, 0));
	if (depth < position.z)
		output.color.w = 0.0;
}
#	endif

#	if defined(EFFECTS11_CELESTIAL_EXTINCTION) || defined(EFFECTS11_SKY_GRADIENT) || defined(EFFECTS11_CLOUD_SUN)
float3 PresetSkyDirection(float3 position)
{
	// FO4: sky vertices and the captured eye are both relative to PosAdjust.
	return SkyScattering::SafeNormalize(position - FrameBuffer::ViewToWorld(0.0));
}
#	endif

#	if defined(EFFECTS11_CELESTIAL_EXTINCTION) && defined(HORIZFADE)
float3 ShadeStars(float4 starTexel, float2 uv)
{
	float3 color = starTexel.xyz;
	[branch] if (SharedData::enbSettings.EnableAnimatedStars)
	{
		uint2 textureSize;
		texture0.GetDimensions(textureSize.x, textureSize.y);
		uint seed = Random::iqint3(uint2(floor(frac(uv) * textureSize)));
		float2 star = Random::f2(seed);
		float4 quad = texture0.GatherAlpha(sampler0, uv);
		float isolation = max(max(quad.x, quad.y), max(quad.z, quad.w)) - dot(quad, 0.25);
		float mask = saturate(isolation * SharedData::enbSettings.StarsAnimationDensity - 0.5);
		float rate = SharedData::enbSettings.StarsAnimationTime * (2.0 + 6.0 * star.y);
		float wave = 0.5 + 0.5 * sin(Math::TAU * frac(SharedData::Timer * rate + star.x));
		color *= 1.0 + wave * wave * mask * SharedData::enbSettings.StarsAnimationIntensity * 0.3;
	}
	float3 squared = color * color;
	color = lerp(color, squared * squared, SharedData::enbSettings.StarsCurve);
	return max(color, 0.0) * SharedData::enbSettings.StarsIntensity;
}
#	endif

#	if defined(EFFECTS11_PROCEDURAL_SUN) || defined(EFFECTS11_CLOUD_SUN)
bool HasCloudOcclusion()
{
#		ifdef CLOUD_SHADOWS
	// FO4: the feature can be disabled or waiting for its first complete cube.
	if (SharedData::cloudShadowsSettings.Opacity > 0.0 && (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld)) {
		uint width, height;
		CloudShadows::CloudShadowsTexture.GetDimensions(width, height);
		return width > 0 && height > 0;
	}
#		endif
	return false;
}

// Scale the disc by the sunlight divided by the tint applied after this pass.
void EvaluateProceduralSun(float3 viewDirection, float3 sunTint, float haloIntensity, out float3 color, out float coverage)
{
	color = 0.0;
	coverage = 0.0;

	float cosTheta = clamp(dot(viewDirection, SharedData::SunDirection.xyz), -1.0, 1.0);
	float influenceCos = ProceduralSun::GetInfluenceCos(
		SharedData::enbSettings.ProceduralSunDiskCos,
		true,
		SharedData::enbSettings.ProceduralSunHaloCos,
		haloIntensity);
	[branch] if (cosTheta <= influenceCos) return;

	float discRadiance = SharedData::enbSettings.ProceduralSunDiskRadiance * max(Color::RGBToLuminance(SharedData::DirLightColor.xyz), 0.0) /
	                     max(Color::RGBToLuminance(sunTint), 1e-5);

	SunDisc::Evaluate(
		cosTheta,
		SharedData::enbSettings.ProceduralSunDiskCos,
		SharedData::enbSettings.ProceduralSunEdgeSoftness,
		SharedData::enbSettings.ProceduralSunHaloCos,
		SharedData::enbSettings.ProceduralSunHaloFalloff,
		discRadiance,
		haloIntensity,
		color,
		coverage);
}
#	endif

#	ifdef EFFECTS11_CLOUD_SUN
void ApplyCloudSun(inout float4 color, float3 viewDirection, float cloudTextureAlpha)
{
	float3 sunTint = SharedData::SunColor.xyz / SharedData::SunColor.w;
	float3 sunColor;
	float sunCoverage;
	EvaluateProceduralSun(viewDirection, sunTint, SharedData::enbSettings.ProceduralSunHaloIntensity, sunColor, sunCoverage);
	[branch] if (sunCoverage <= 0.0) return;

	float sunBehind = Color::RGBToLuminance(sunColor * sunCoverage * SharedData::SunColor.xyz);
	[branch] if (!HasCloudOcclusion())
	{
		// A deeper cloud hides a bright disc when no cloud-occlusion cube is available.
		float sunContrast = saturate(sunBehind / max(ProceduralSun::CloudSunContrast * Color::RGBToLuminance(color.xyz), 1e-5) - 1.0);
		float cloudAlpha = color.w;
		color.w = 1.0 - pow(1.0 - cloudAlpha, lerp(1.0, ProceduralSun::CloudExtinction, sunContrast * cloudAlpha));

		// The halo the deeper cloud hides comes back as a smooth glow, so clouds around the sun stay lit without its sharp rim
		float haloPlateau = ProceduralSun::EvaluateHaloPlateau(
			dot(viewDirection, SharedData::SunDirection.xyz),
			SharedData::enbSettings.ProceduralSunDiskCos,
			SharedData::enbSettings.ProceduralSunHaloCos,
			SharedData::enbSettings.ProceduralSunHaloFalloff);
		color.xyz += (color.w - cloudAlpha) / max(color.w, 1e-6) * SharedData::enbSettings.ProceduralSunHaloIntensity * haloPlateau * SharedData::SunColor.xyz;
	}

	// Thin texture passes the disc on through alpha, which cannot show a sun an earlier layer already hid
	float3 discColor;
	float discCoverage;
	EvaluateProceduralSun(viewDirection, sunTint, 0.0, discColor, discCoverage);
	float discShare = saturate(Color::RGBToLuminance(discColor * discCoverage * SharedData::SunColor.xyz) / max(sunBehind, 1e-5));
	float cloudClear = 1.0 - cloudTextureAlpha;
	color.w *= 1.0 - cloudClear * cloudClear * cloudClear * discShare;
}

void ApplyPresetClouds(inout float4 color, float4 texel, float3 position)
{
	if (FO4SharedData::PresetSky == 0)
		return;

	// FO4: preserve the texture crossfade and vertex fade, including the weather's cloud opacity.
	float textureAlpha = saturate(texel.a);
	color.a = saturate(color.a * FO4SharedData::PresetCloudOpacity * (1.0 + textureAlpha * SharedData::enbSettings.CloudsVertexAlphaBoost));
	[branch] if (color.a <= 0.0) return;

	float3 cloud = SharedData::enbSettings.CloudsCurve > 0.0 ? pow(max(color.rgb, 0.0), SharedData::enbSettings.CloudsCurve) : 1.0;
	color.rgb = max(0.0, lerp(cloud, dot(cloud, 1.0 / 3.0), SharedData::enbSettings.CloudsDesaturation)) *
	            SharedData::enbSettings.CloudsIntensity * SharedData::enbSettings.CloudsColorFilter;

	bool scattering = SharedData::enbSettings.EnableCloudsScattering != 0;
	bool sun = SharedData::enbSettings.EnableProceduralSun && SharedData::enbSettings.SunBillboardTan > 0.0 && SharedData::SunColor.w > 0.0;
	[branch] if (!scattering && !sun && SharedData::enbSettings.CloudsEdgeIntensity <= 0.0) return;

	float3 direction = PresetSkyDirection(position);
	float brightness = max(dot(texel.rgb, 1.0 / 3.0), 0.0);
	float gray = GuardedPow(brightness, SharedData::enbSettings.CloudsCurve);
	color.rgb = SkyScattering::ShadeCloud(color.rgb, textureAlpha, gray, brightness, direction, scattering);
	[branch] if (sun)
		ApplyCloudSun(color, direction, textureAlpha);
}
#	endif

float4 motionVector(float4 currentPosition, float4 previousPosition)
{
	float2 current;
	current.x = dot(UnjitteredWorldToClip[0], currentPosition);
	current.y = dot(UnjitteredWorldToClip[1], currentPosition);
	float currentW = dot(UnjitteredWorldToClip[3], currentPosition);
	current /= currentW;

	float2 previous;
	previous.x = dot(PreviousWorldToClip[0], previousPosition);
	previous.y = dot(PreviousWorldToClip[1], previousPosition);
	float previousW = dot(PreviousWorldToClip[3], previousPosition);
	previous /= previousW;

	return float4((current - previous) * float2(-0.5, 0.5), 1.0, 1.0);
}

#	ifdef OCCLUSION
float4 main(float4 position : SV_POSITION) : SV_Target0
{
	return float4(0.0, 0.0, 0.0, 1.0);
}
#	endif

#	ifdef DITHER
#		ifdef TEX
#		else
struct PS_INPUT_SKY
{
	float4 screenPosition: SV_POSITION;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
#			ifdef EFFECTS11_SKY_GRADIENT
	nointerpolation float3 SkyBlendColor0: TEXCOORD3;
	nointerpolation float3 SkyBlendColor2: TEXCOORD4;
#			endif
};

PS_OUTPUT main(PS_INPUT_SKY input)
{
	PS_OUTPUT output;
	float3 color = input.color;
#			ifdef EFFECTS11_SKY_GRADIENT
	[branch] if (FO4SharedData::PresetSky)
	{
		float3 viewDirection = PresetSkyDirection(input.currentPosition.xyz);
		if (SharedData::enbSettings.UseProceduralGradientWeights) {
			float weight = GuardedPow(1.0 - saturate(viewDirection.z), SharedData::enbSettings.ProceduralGradientWeightCurve);
			color = lerp(input.SkyBlendColor2, input.SkyBlendColor0, weight);
		}
		[branch] if (SharedData::enbSettings.EnableCloudsScattering)
			color = SkyScattering::ApplySkyScattering(color, input.SkyBlendColor2, viewDirection) + SkyScattering::GetMoonGlow(viewDirection);
	}
#			endif
	if (PParams[0].y > 0.0) {
		color *= PParams[0].y;
	}

	float occlusion = texture2.Sample(sampler2, DitherTexel(input.screenPosition.xy) * 0.125).x;
	occlusion = occlusion * 0.0078125 - 0.001953125;
#			ifdef EFFECTS11_SKY_GRADIENT
	// FO4 already adds noise near black. Match the preset's transition to multiplicative noise above black.
	[branch] if (FO4SharedData::PresetSky && SharedData::enbSettings.FixBlackCrush)
	{
		float3 additive = max(color + occlusion, 0.0);
		output.color = float4(lerp(additive, color * (1.0 + 10.0 * occlusion), saturate(dot(color, 8.0))), 1.0);
	}
	else
#			endif
		output.color = float4(color + occlusion, 1.0);
	output.motion = motionVector(input.currentPosition, input.previousPosition);
	return output;
}
#		endif
#	endif

#	ifdef TEX
#		ifdef MOONMASK
struct PS_INPUT_MOON_AND_STARS_MASK
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord: TEXCOORD0;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

PS_OUTPUT main(PS_INPUT_MOON_AND_STARS_MASK input)
{
	PS_OUTPUT output;
	float4 texel = texture0.Sample(sampler0, input.texcoord);
	texel.w = pow(texel.w, 2.2);
	output.color = texel;
	clip(texel.w - (1.0 / 255.0));
	output.motion = motionVector(input.currentPosition, input.previousPosition);
	return output;
}
#		endif
#	endif

#	ifdef HORIZFADE
struct PS_INPUT_STARS
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord: TEXCOORD0;
	float fade: TEXCOORD2;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

PS_OUTPUT main(PS_INPUT_STARS input)
{
	PS_OUTPUT output;
	float4 texel = texture0.Sample(sampler0, input.texcoord);
#		ifdef EFFECTS11_CELESTIAL_EXTINCTION
	[branch] if (FO4SharedData::PresetSky)
		texel.rgb = ShadeStars(texel, input.texcoord);
#		endif
	float4 color = texel * input.color;
	output.color.w = color.w * input.fade;
	if (PParams[0].y > 0.0) {
		color.xyz *= PParams[0].y;
	}
	output.color.xyz = color.xyz * 1.5;
#		ifdef EFFECTS11_CELESTIAL_EXTINCTION
	[branch] if (FO4SharedData::PresetSky && SharedData::enbSettings.EnableCloudsScattering)
		output.color *= SkyScattering::GetCelestialExtinction(PresetSkyDirection(input.currentPosition.xyz));
#		endif
	output.motion = motionVector(input.currentPosition, input.previousPosition);
	return output;
}
#	endif

#	ifdef TEX
#		ifdef MOONMASK
#		else
#			ifdef CLOUDS
#			else
#				ifdef DITHER
#				else
struct PS_INPUT_TEXTURE
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord: TEXCOORD0;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

#					ifdef EFFECTS11_PROCEDURAL_SUN
float4 ShadeSun(PS_INPUT_TEXTURE input)
{
	float3 viewDirection = PresetSkyDirection(input.currentPosition.xyz);
	float3 radiance;
	float coverage;
	EvaluateProceduralSun(viewDirection, input.color.rgb, SharedData::enbSettings.ProceduralSunHaloIntensity, radiance, coverage);
#						ifdef CLOUD_SHADOWS
	// The following cloud draws supply one layer of extinction.
	[branch] if (coverage > 0.0 && HasCloudOcclusion())
	{
		float opacity = saturate(CloudShadows::CloudShadowsTexture.SampleLevel(sampler0, viewDirection, 0));
		radiance *= pow(1.0 - opacity, (ProceduralSun::CloudExtinction - 1.0) * opacity);
	}
#						endif
	// A transparent centre in the sun texture hides the disc.
	float alpha = saturate(texture0.SampleLevel(sampler0, 0.5, 0).a);
	float4 sun = float4(radiance * input.color.rgb, coverage * alpha * input.color.a);
	return ProceduralSun::ToAdditiveBlend(sun, SharedData::enbSettings.ProceduralSunRadianceLimit);
}
#					endif

PS_OUTPUT main(PS_INPUT_TEXTURE input)
{
	PS_OUTPUT output;
	float4 texel = texture0.Sample(sampler0, input.texcoord);
#					ifdef EFFECTS11_PROCEDURAL_SUN
	// The glare quad shares HDRSun's gain but never carries a second procedural disc.
	bool sun = FO4SharedData::PresetSky && (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::IsSun) &&
	           !(Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::IsSunGlare);
	bool moon = FO4SharedData::PresetSky && (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::IsMoon);
	[branch] if (moon)
	{
		float2 edge = abs(input.texcoord * 2.0 - 1.0);
		texel.rgb = pow(max(texel.rgb, 0.0), SharedData::enbSettings.MoonCurve);
		if (max(edge.x, edge.y) > 0.985)
			texel = 0.0;
	}
	// FO4: the physical disc already includes the HDR sunlight scale. Keep stock gain and alpha decoding on textured sprites.
	[branch] if (sun && SharedData::enbSettings.EnableProceduralSun && SharedData::enbSettings.SunBillboardTan > 0.0)
		output.color = ShadeSun(input);
	else
#					endif
	{
#					ifdef HDR_OUTPUT
		texel.xyz *= HDRSun::GetHdrSunGain(input.texcoord, texel);
#					endif
		float3 color = texel.xyz * input.color.xyz;
		output.color.w = pow(texel.w, 2.2) * input.color.w;
		if (PParams[0].y > 0.0) {
			color *= PParams[0].y;
		}
		output.color.xyz = color;
	}
#					ifdef EFFECTS11_PROCEDURAL_SUN
	[branch] if (moon && SharedData::enbSettings.EnableCloudsScattering)
		output.color *= SkyScattering::GetCelestialExtinction(PresetSkyDirection(input.currentPosition.xyz));

	// FO4: t17 is world depth. Reflections use another camera, and a missing scene depth reads zero.
	[branch] if (sun && (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::InWorld) && output.color.a > 0.0)
	{
		float depth = SharedData::DepthTexture.Load(int3(input.screenPosition.xy, 0)).x;
		if (depth > 0.0 && depth < input.screenPosition.z)
			output.color.a = 0.0;
	}
#					endif
	output.motion = motionVector(input.currentPosition, input.previousPosition);
	return output;
}
#				endif
#			endif
#		endif
#	endif

#	ifdef TEX
#		ifdef CLOUDS
#			ifdef TEXLERP
#			else
#				ifdef TEXFADE
#				else
struct PS_INPUT_CLOUDS
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord: TEXCOORD0;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

PS_OUTPUT main(PS_INPUT_CLOUDS input)
{
	PS_OUTPUT output;
	float4 texel = texture0.Sample(sampler0, input.texcoord);
	float3 color = texel.xyz * input.color.xyz;
	output.color.w = texel.w * input.color.w;
	if (PParams[0].y > 0.0) {
		color *= PParams[0].y;
	}
	output.color.xyz = color;
	output.motion = motionVector(input.currentPosition, input.previousPosition);
#					if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_CLOUDS)
	ApplyPresetClouds(output.color, texel, input.currentPosition.xyz);
#					endif
#					if defined(CLOUD_SHADOWS) && defined(CLOUDS)
	WriteCloudShadows(output, input.screenPosition);
#					endif
	return output;
}
#				endif
#			endif
#		endif
#	endif

#	ifdef TEX
#		ifdef CLOUDS
#			ifdef TEXLERP
struct PS_INPUT_CLOUDS_LERP
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord0: TEXCOORD0;
	float2 texcoord1: TEXCOORD1;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

PS_OUTPUT main(PS_INPUT_CLOUDS_LERP input)
{
	PS_OUTPUT output;
	float4 color0 = texture0.Sample(sampler0, input.texcoord0);
	float4 color1 = texture1.Sample(sampler1, input.texcoord1);
	float4 blended = lerp(color0, color1, PParams[0].x);
	float3 color = blended.xyz * input.color.xyz;
	output.color.w = blended.w * input.color.w;
	if (PParams[0].y > 0.0) {
		color *= PParams[0].y;
	}
	output.color.xyz = color;
	output.motion = motionVector(input.currentPosition, input.previousPosition);
#				if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_CLOUDS)
	ApplyPresetClouds(output.color, blended, input.currentPosition.xyz);
#				endif
#				if defined(CLOUD_SHADOWS) && defined(CLOUDS)
	WriteCloudShadows(output, input.screenPosition);
#				endif
	return output;
}
#			endif
#		endif
#	endif

#	ifdef TEX
#		ifdef CLOUDS
#			ifdef TEXFADE
struct PS_INPUT_CLOUDS_FADE
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord: TEXCOORD0;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

PS_OUTPUT main(PS_INPUT_CLOUDS_FADE input)
{
	PS_OUTPUT output;
	float4 texel = texture0.Sample(sampler0, input.texcoord);
	float3 color = texel.xyz * input.color.xyz;
	float alpha = saturate(PParams[0].x - 0.4) * texel.w * input.color.w;
	output.color.w = alpha * (5.0 / 3.0);
	if (PParams[0].y > 0.0) {
		color *= PParams[0].y;
	}
	output.color.xyz = color;
	output.motion = motionVector(input.currentPosition, input.previousPosition);
#				if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_CLOUDS)
	ApplyPresetClouds(output.color, texel, input.currentPosition.xyz);
#				endif
#				if defined(CLOUD_SHADOWS) && defined(CLOUDS)
	WriteCloudShadows(output, input.screenPosition);
#				endif
	return output;
}
#			endif
#		endif
#	endif

#	ifdef TEX
#		ifdef DITHER
struct PS_INPUT_SUN_GLARE
{
	float4 screenPosition: SV_POSITION;
	float2 texcoord: TEXCOORD0;
	float4 color: COLOR0;
	float4 currentPosition: POSITION0;
	float4 previousPosition: POSITION1;
};

PS_OUTPUT main(PS_INPUT_SUN_GLARE input)
{
	PS_OUTPUT output;
	float4 texel = texture0.Sample(sampler0, input.texcoord);
#			ifdef HDR_OUTPUT
	texel.xyz *= HDRSun::GetHdrSunGain(input.texcoord, texel);
#			endif
	float3 color = texel.xyz * input.color.xyz;
	if (PParams[0].y > 0.0) {
		color *= PParams[0].y;
	}

	float occlusion = texture2.Sample(sampler2, DitherTexel(input.screenPosition.xy) * 0.125).x;
	occlusion = occlusion * 0.0078125 - 0.001953125;
	output.color = float4(color + occlusion, 1.0);
	output.motion = motionVector(input.currentPosition, input.previousPosition);
	return output;
}
#		endif
#	endif
#endif
