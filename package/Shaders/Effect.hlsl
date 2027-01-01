#if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS)
#	include "FO4/FO4ShaderData.hlsli"
#	if defined(PARTICLES) && !defined(MEMBRANE) && !defined(PIPBOY_SCREEN) && !defined(PARTICLE_DISTORTION) && !defined(ENVCUBE_RAIN) && !defined(ENVCUBE_SNOW)
#		define FO4_PRESET_PARTICLE
#	endif
#endif

#ifdef BSEFFECT_PS_SOURCE
#	if defined(ENVCUBE_RAIN) || defined(ENVCUBE_SNOW)
#		define WEATHER
#	endif
#	include "FO4/EffectGlass.hlsli"
#	include "FO4/FogConsumer.hlsli"
#	include "FO4/EffectLightingConsumer.hlsli"
#	include "FO4/RealRainConsumer.hlsli"
#	if defined(LIGHTING) && defined(LIGHT_LIMIT_FIX)
#		include "FO4/ForwardPosition.hlsli"
#		include "FO4/LightLimitFixForward.hlsli"
#	endif
#	if defined(FO4_EFFECT_LIGHTING) || (defined(LIGHTING) && defined(LIGHT_LIMIT_FIX))
cbuffer PerFrame : register(b12)
{
	row_major float4x4 FirstPersonClipToView : packoffset(c24);
};
#	endif
// FO4: only lit or shadowed variants move the test; stock keeps its clip order.
#	if !defined(MEMBRANE) && (defined(FO4_EFFECT_LIGHTING) || (defined(LIGHTING) && defined(LIGHT_LIMIT_FIX)) || defined(FO4_EFFECT_FALLOFF_SHADOW) || defined(FO4_PRESET_VOLUMETRIC_FOG))
#		define FO4_EFFECT_EARLY_ALPHA_TEST
#	endif

Texture2D<float4> TexBaseSampler : register(t0);
SamplerState SampBaseSampler : register(s0);
#	if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS) && defined(ENVCUBE_RAIN)
Texture2D<float4> DropScene : register(t54);

float4 DropSample(float2 uv, float2 dx, float2 dy)
{
	if (FO4SharedData::PresetDropTexture)
		return TexBaseSampler.SampleGrad(SampBaseSampler, uv, dx, dy);
	float2 q = frac(uv) * 2.0 - 1.0;
	float opacity = saturate(1.0 - dot(q * float2(3.5, 1.0), q * float2(3.5, 1.0)));
	return float4(1.0, 1.0, 1.0, opacity * opacity);
}

float4 DropTexture(float2 uv)
{
	float2 dx = ddx(uv);
	float2 dy = ddy(uv);
	if (!FO4SharedData::PresetDropEnabled)
		return TexBaseSampler.SampleGrad(SampBaseSampler, uv, dx, dy);
	float blur = FO4SharedData::PresetMotionBlur;
	if (FO4SharedData::PresetDropSamples == 1 && blur == 0.0)
		return DropSample(uv, dx, dy);
	float2 x = FO4SharedData::PresetDropSamples > 1 ? 0.25 * dx : 0.0;
	float2 y = FO4SharedData::PresetDropSamples > 1 ? 0.25 * dy : 0.0;
	float2 drift = float2(0.0, blur * 0.04);
	return 0.25 * (DropSample(uv - x - y - 3.0 * drift, dx, dy) + DropSample(uv + x - y - drift, dx, dy) +
					  DropSample(uv - x + y + drift, dx, dy) + DropSample(uv + x + y + 3.0 * drift, dx, dy));
}

// Rain blends additively. Only add the difference between the bent ray and the original one.
float3 DropOffset(float2 pixel, float coverage, float strength)
{
	uint width, height;
	DropScene.GetDimensions(width, height);
	if (width == 0 || height == 0)
		return 0.0;
	float2 size = float2(width, height);
	float2 slope = float2(ddx(coverage), ddy(coverage));
	float2 shift = slope * rsqrt(0.0625 + dot(slope, slope)) * (strength * height * 0.006);
	float2 bent = clamp(pixel + shift, 0.5, size - 0.5) / size;
	float3 original = DropScene.Load(int3(pixel, 0)).rgb;
	return DropScene.SampleLevel(SampBaseSampler, bent, 0).rgb - original;
}
#	endif
#	if defined(PIPBOY_SCREEN)
Texture2D<float4> TexPipboySampler : register(t6);
SamplerState SampPipboySampler : register(s6);
#	endif
#	if defined(GRAYSCALE_TO_COLOR) || defined(GRAYSCALE_TO_ALPHA)
Texture2D<float4> TexGrayscaleSampler : register(t4);
SamplerState SampGrayscaleSampler : register(s4);
#	endif
#	if defined(SOFT)
Texture2D<float4> TexDepthSampler : register(t3);
#	endif
#	if defined(ENVMAP) || defined(PARTICLE_DISTORTION) || (defined(MEMBRANE) && !defined(NORMALS))
Texture2D<float4> TexNormalDistortionSampler : register(t1);
SamplerState SampNormalDistortionSampler : register(s1);
#	endif
#	if defined(MEMBRANE) && defined(ALPHA_TEST)
Texture2D<float4> TexNoiseSampler : register(t2);
SamplerState SampNoiseSampler : register(s2);
#	endif
#	if defined(ENVMAP)
TextureCube<float4> TexEnvmapSampler : register(t5);
SamplerState SampEnvmapSampler : register(s5);
#	endif
#	if defined(ENVMAP) || defined(PARTICLE_DISTORTION)
Texture2D<float4> TexEffectMaskSampler : register(t7);
SamplerState SampEffectMaskSampler : register(s7);
#	endif
#	if defined(WEATHER)
Texture2D<float4> TexWeatherDepth : register(t8);
#	endif

#	if defined(UI_MASK_RECTS)
cbuffer UIMaskData : register(b0)
{
	float4 UIMaskPadding[2];
	float4 UIMaskRectParams;
	float4 UIMaskRects[16];
	float4 UIMaskRectColors_row0;
};
#	elif defined(SOFT) || defined(PIPBOY_SCREEN)
cbuffer CameraData : register(b0)
{
	float4 CameraData_row0;  // Effect camera parameters.
#		if defined(PIPBOY_SCREEN)
	float4 PipboyParams;
#		endif
};
#	endif

// FO4: OG fxc keeps this slot when unused; stock membrane PS omits it.
#	if !defined(MEMBRANE)
cbuffer PerMaterial : register(b1)
{
	float4 BaseColor;
	float4 BaseColorScale;
#		if defined(UI_MASK_RECTS)
	float4 BaseColorScale_row1;
#		else
	float4 LightingInfluence;
#		endif
#		if defined(ENVMAP) || defined(PARTICLE_DISTORTION) || defined(WEATHER)
#			if defined(ENVMAP) || defined(PARTICLE_DISTORTION)
	float4 EnvmapScale_row0;
#			else
	float4 LightingInfluence_row1;
#			endif
#		endif
#		if defined(WEATHER)
	float4 OcclusionMapSize;  // Weather depth-map size.
#		endif
};
#	endif

cbuffer PerGeometry : register(b2)
{
	float4 PLightPositionX;
	float4 PLightPositionY;
	float4 PLightPositionZ;
	float4 PSpotDirX;
	float4 PSpotDirY;
	float4 PSpotDirZ;
	float4 PSpotPower;                     // Spot exponent.
	float4 PSpotAngle;                     // Cosine of the spotlight half-angle.
	float4 PLightingRadiusInverseSquared;  // Used as a linear inverse radius.
	float4 PLightColorR;
	float4 PLightColorG;
	float4 PLightColorB;
	float4 DLightColor;
	float4 PropertyColor;
	float4 AlphaTestRef;
#	if defined(MEMBRANE)
	float4 MembraneRimColor;
	float4 MembraneVars;
#	endif
};

struct PSInput
{
	float4 Position: SV_POSITION0;
	float4 TexCoord0: TEXCOORD0;
#	if defined(ENVMAP) || defined(MEMBRANE) || defined(PIPBOY_SCREEN)
	float4 EyeVector: TEXCOORD4;
#	endif
#	if defined(WEATHER)
	float4 WeatherCoord: TEXCOORD3;
#	endif
#	if defined(FO4_REAL_RAIN)
	float4 RaindropData: TEXCOORD2;
#	endif
#	if defined(ENVMAP)
	float3 Tangent: TEXCOORD7;
	float3 Bitangent: TEXCOORD8;
	float3 Normal: TEXCOORD9;
#	endif
#	if defined(VC)
	float4 Color: COLOR0;
#	endif
	float4 FogParam: COLOR1;
#	if defined(PIPBOY_SCREEN) || (defined(MEMBRANE) && (defined(SKINNED) || defined(NORMALS)))
	float3 TBN0: TEXCOORD1;
#	endif
#	if defined(MEMBRANE) && !defined(NORMALS) && defined(SKINNED)
	float3 TBN1: TEXCOORD2;
	float3 TBN2: TEXCOORD3;
#	endif
#	if defined(LIGHTING)
	float3 MSPosition: TEXCOORD6;
#	endif
#	if defined(PARTICLES)
	float3 ParticlePosition: TEXCOORD5;
#	elif defined(SOFT)
	float3 ParticlePosition: TEXCOORD5;
#	endif
};

struct PSOutput
{
	float4 Color: SV_Target0;
#	if defined(FO4_EFFECT_GLASS)
	// Dual-source blending reads it as the second source.
	float4 Blocked: SV_Target1;
#	endif
};

#	if defined(LIGHTING)
float3 GetLightingColor(float3 msPosition
#		if defined(FO4_EFFECT_LIGHTING)
	,
	float3 screenPosition
#		endif
)
{
	float4 lightDistX = msPosition.xxxx - PLightPositionX;
	float4 lightDistY = msPosition.yyyy - PLightPositionY;
	float4 lightDistZ = msPosition.zzzz - PLightPositionZ;
	float4 lightDistance = sqrt(
		lightDistX * lightDistX +
		lightDistY * lightDistY +
		lightDistZ * lightDistZ);
	float4 lightFadeMul = saturate(lightDistance * PLightingRadiusInverseSquared);
	lightFadeMul = 1.0.xxxx - lightFadeMul * lightFadeMul;
	lightFadeMul = pow(lightFadeMul, 2.2);

	lightDistance = max(lightDistance, 0.001);
	lightDistX /= lightDistance;
	lightDistY /= lightDistance;
	lightDistZ /= lightDistance;

	float4 spotFade = saturate(
		lightDistX * PSpotDirX +
		lightDistY * PSpotDirY +
		lightDistZ * PSpotDirZ);
	spotFade = saturate(
		1.0.xxxx -
		(1.0.xxxx - spotFade) /
			(-PSpotAngle + 1.0.xxxx));
	float4 spotPower = (bool4)PSpotPower ?
	                       min(pow(spotFade, PSpotPower), 1.0.xxxx) :
	                       1.0.xxxx;
	lightFadeMul *= spotPower;

	float3 color = DLightColor.xyz;
#		if defined(FO4_EFFECT_LIGHTING)
	color = FO4EffectLighting::GetLightingColor(color, screenPosition, FirstPersonClipToView);
#		elif defined(FO4_PRESET_PARTICLE)
	if (FO4SharedData::PresetMaterials)
		color *= SharedData::enbSettings.ParticleLightingInfluence;
#		endif
#		if defined(LIGHT_LIMIT_FIX)
	// FO4: the cluster loop in main replaces native lanes while LLF is healthy.
	[branch] if (FO4LightLimitFix::UseClusteredLights()) return color;
#		endif
#		if defined(FO4_EFFECT_GLASS)
	if (FO4EffectGlass::Current.active)
		lightFadeMul *= FO4EffectGlass::FilmShare;
#		endif
#		ifdef FO4_PRESET_PARTICLE
	if (FO4SharedData::PresetMaterials)
		lightFadeMul *= SharedData::enbSettings.ParticlePointLightingInfluence;
#		endif
	color.x += dot(PLightColorR * lightFadeMul, 1.0.xxxx);
	color.y += dot(PLightColorG * lightFadeMul, 1.0.xxxx);
	color.z += dot(PLightColorB * lightFadeMul, 1.0.xxxx);
	return color;
}
#	endif

// FO4: macros keep the stock clip tokens, so stock bytes stay identical.
#	if defined(GRAYSCALE_TO_ALPHA)
#		define FO4_EFFECT_ALPHA_TEST_SCALE
#	elif defined(PIPBOY_SCREEN) && defined(ENVMAP)
#		define FO4_EFFECT_ALPHA_TEST_SCALE alphaTest *= PropertyColor.w;
#	else
#		define FO4_EFFECT_ALPHA_TEST_SCALE \
			alphaTest = PropertyColor.w;    \
			alphaTest *= baseColor.w;
#	endif
#	define FO4_EFFECT_ALPHA_TEST_REF                            \
		float alphaTest = baseColor.w;                           \
		FO4_EFFECT_ALPHA_TEST_SCALE alphaTest -= AlphaTestRef.x; \
		clip(alphaTest);
#	if defined(TEXTURE) && !defined(PARTICLE_DISTORTION)
#		define FO4_EFFECT_BASE_TEXTURE_ALPHA baseTexColor.w
#	else
#		define FO4_EFFECT_BASE_TEXTURE_ALPHA TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy).w
#	endif
#	define FO4_EFFECT_ALPHA_TEST_TEXTURE \
		[branch] if (AlphaTestRef.y < 1.0) { clip(AlphaTestRef.y - FO4_EFFECT_BASE_TEXTURE_ALPHA); }

PSOutput main(PSInput input)
{
	PSOutput output;
#	if defined(UI_MASK_RECTS)
	float baseTextureAlpha =
		TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy).w;
	float baseAlpha = baseTextureAlpha * BaseColor.w;
	float alpha = baseAlpha * PropertyColor.w;

	float alphaTest = PropertyColor.w;
	alphaTest *= baseAlpha;
	alphaTest -= AlphaTestRef.x;
	clip(alphaTest);
	[branch] if (AlphaTestRef.y < 1.0)
	{
		clip(AlphaTestRef.y - baseTextureAlpha);
	}

	int maskRectCount = (int)UIMaskRectParams.x;
	float maskedAlpha = alpha;
	float mask = 0.0;
	[loop] for (int maskRectIndex = 0;
		maskRectIndex < maskRectCount;
		++maskRectIndex)
	{
		float4 maskRect = UIMaskRects[maskRectIndex];
		bool verticalFade = maskRect.x < 0.0;
		float left = verticalFade ? -maskRect.x : maskRect.x;
		float2 horizontalDistance =
			float2(left - input.TexCoord0.x, input.TexCoord0.x - maskRect.z);
		float farY = input.TexCoord0.y - maskRect.w;
		float2 verticalDistance =
			float2(maskRect.y - input.TexCoord0.y, farY);
		float rectDistance = max(
			max(horizontalDistance.x, horizontalDistance.y),
			max(verticalDistance.x, verticalDistance.y));
		float rectMask = 1.0 - UIMaskRectParams.y * rectDistance;
		mask = max(rectMask, mask);

		bool insideFade =
			verticalFade &&
			input.TexCoord0.y >= maskRect.y - 0.0025 &&
			input.TexCoord0.y <= maskRect.w + 0.0025;
		[branch] if (insideFade)
		{
			maskedAlpha *=
				(input.TexCoord0.y - maskRect.y) /
				(maskRect.w - maskRect.y);
		}
	}

	mask = saturate(mask);
	output.Color.w = maskedAlpha * mask * UIMaskRectParams.w;
	bool useLinearColor = UIMaskRectParams.z != 0.0;
	float3 gammaMaskColor = pow(UIMaskRectColors_row0.xyz, 2.2);
	output.Color.xyz =
		useLinearColor ? UIMaskRectColors_row0.xyz : gammaMaskColor;
#		if defined(PREMULTIPLY_ALPHA)
	output.Color.xyz *= output.Color.w;
#		endif
#		if defined(HDR_OUTPUT)
	// fp16 RT0 lacks the UNORM clamp that zeroes NaN from degenerate fades.
	output.Color = saturate(output.Color);
#		endif
#	else
#		if defined(WEATHER)
	float2 weatherPixel = input.WeatherCoord.xy + 1.0;
	weatherPixel *= OcclusionMapSize.x;
	weatherPixel *= 0.5;
	int2 weatherPixelInt = (int2)weatherPixel;
	float weatherDepth =
		TexWeatherDepth.Load(int3(weatherPixelInt, 0)).x;
	clip(weatherDepth - input.WeatherCoord.z);
#		endif
#		if defined(FO4_REAL_RAIN)
	[branch] if (SharedData::realRainSettings.Enable)
	{
		output.Color = FO4RealRain::GetDropColor(input.Position.xyz, input.RaindropData);
		return output;
	}
#		endif
#		if defined(VC)
#			if defined(SHADER_FIXES)
	// The pow below turns a negative color into NaN.
	input.Color = max(input.Color, 0.0);
#			endif
#			if defined(MEMBRANE) && defined(GRAYSCALE_TO_COLOR) && defined(IGNORE_TEX_ALPHA) && !defined(GRAYSCALE_TO_ALPHA) && !defined(ALPHA_TEST)
	float2 membraneVertexColor =
		pow(input.Color.wx, float2(2.2, 1.0));
#			elif defined(MEMBRANE)
	float4 vertexColor = pow(input.Color, 2.2);
#			elif defined(SOFT) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && !defined(TEXTURE)
	float4 vertexColor = pow(input.Color, 5.0 / 2.0);
#			elif defined(SOFT) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA)
	float4 vertexColor =
		pow(input.Color, float4(1.0, 2.2, 2.2, 2.2));
#			elif defined(SOFT) && defined(LIGHTING) && defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR)
	float4 vertexColor =
		pow(input.Color, float4(2.2, 2.2, 2.2, 1.0));
#			elif defined(PARTICLE_DISTORTION) && defined(SOFT) && defined(ADDBLEND) && defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR)
	float4 vertexColor =
		pow(input.Color, float4(2.2, 2.2, 2.2, 1.0));
#			elif defined(PARTICLE_DISTORTION) && defined(SOFT) && !defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA)
	float4 vertexColor = 1.0.xxxx;
	vertexColor.xw =
		pow(input.Color.wx, float2(2.2, 1.0)).yx;
#			elif defined(MULTBLEND) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && !defined(SOFT)
	float4 vertexColor =
		pow(input.Color, float4(1.0, 2.2, 2.2, 2.2));
#			elif defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR) && !defined(SOFT)
	float4 vertexColor =
		pow(input.Color, float4(2.2, 2.2, 2.2, 1.0));
#			else
	float4 vertexColor = pow(input.Color, 2.2);
#			endif
#			if defined(SOFT) && defined(LIGHTING) && (defined(GRAYSCALE_TO_COLOR) || defined(GRAYSCALE_TO_ALPHA))
#				if defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && !defined(TEXTURE)
#				elif defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA)
	float4 grayscaleVertexColor = pow(
		vertexColor,
		float4(1.0, 1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
#				elif (defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR)) || (defined(VC) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && !defined(TEXTURE))
	float4 grayscaleVertexColor = pow(
		vertexColor,
		float4(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2, 1.0));
#				else
	float4 grayscaleVertexColor = pow(vertexColor, 1.0 / 2.2);
#				endif
#			endif
#		endif
#		if defined(VC) && defined(ENVMAP) && defined(TEXTURE) && defined(SOFT) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float2 compositionVertexColor = pow(
		input.Color.xw,
		float2(2.2, 5.0 / 2.0));
#		endif
#		if defined(VC) && defined(PARTICLE_DISTORTION) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float2 particleGrayscaleVertexColor = pow(input.Color.xw, 2.2);
#		endif

#		if defined(MEMBRANE)
#			if defined(ALPHA_TEST) && defined(GRAYSCALE_TO_COLOR) && ((defined(GRAYSCALE_TO_ALPHA) && defined(NORMALS)) || defined(IGNORE_TEX_ALPHA))
	float membraneAlpha =
		TexNoiseSampler.Sample(
						   SampNoiseSampler,
						   input.TexCoord0.zw)
			.w;
#				if defined(VC)
	membraneAlpha *= vertexColor.w;
#				endif
	if (membraneAlpha - AlphaTestRef.x < 0.0) {
		discard;
	}
#			endif
#			if defined(GRAYSCALE_TO_COLOR) && defined(IGNORE_TEX_ALPHA) && !defined(GRAYSCALE_TO_ALPHA)
#				if defined(ALPHA_TEST)
	float membraneGrayscaleColorScale =
		pow(PropertyColor.x, 1.0 / 2.2);
#					if defined(VC)
	membraneGrayscaleColorScale *= input.Color.x;
#					endif
	membraneGrayscaleColorScale *= input.EyeVector.w;
#				else
	float membraneGrayscaleColorScale =
		pow(PropertyColor.x, 1.0 / 2.2);
#					if defined(VC)
#						if defined(GRAYSCALE_TO_COLOR) && defined(IGNORE_TEX_ALPHA) && !defined(GRAYSCALE_TO_ALPHA) && !defined(ALPHA_TEST)
	membraneGrayscaleColorScale =
		membraneVertexColor.y * membraneGrayscaleColorScale;
#						else
	membraneGrayscaleColorScale *= vertexColor.x;
#						endif
#					endif
	membraneGrayscaleColorScale *= input.EyeVector.w;
#				endif
#			endif
#			if !(defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA))
	float4 baseTexColor =
		TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy);
	float4 baseColor = baseTexColor;
#				if defined(IGNORE_TEX_ALPHA) || defined(GRAYSCALE_TO_ALPHA)
	baseColor.w = 1.0;
#				endif
	float4 baseColorMul = PropertyColor;
#				if defined(VC)
#					if defined(GRAYSCALE_TO_COLOR) && defined(IGNORE_TEX_ALPHA) && !defined(GRAYSCALE_TO_ALPHA) && !defined(ALPHA_TEST)
	baseColorMul.xw *= membraneVertexColor.yx;
#					else
	baseColorMul *= vertexColor;
#					endif
#				endif
#				if !defined(GRAYSCALE_TO_ALPHA)
	baseColor = baseColorMul * baseColor;
#				endif
#			endif
#			if defined(NORMALS)
	float3 membraneNormal = input.TBN0;
#			else
	float3 membraneNormal =
		TexNormalDistortionSampler.Sample(
									  SampNormalDistortionSampler,
									  input.TexCoord0.zw)
				.xzy *
			2.0 -
		1.0;
#				if defined(SKINNED)
	membraneNormal = mul(
		membraneNormal,
		transpose(float3x3(input.TBN0, input.TBN1, input.TBN2)));
#				endif
#			endif
#			if defined(ALPHA_TEST) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && !defined(NORMALS)
	float membraneAlpha =
		TexNoiseSampler.Sample(
						   SampNoiseSampler,
						   input.TexCoord0.zw)
			.w;
#				if defined(VC)
	membraneAlpha *= vertexColor.w;
#				endif
	clip(membraneAlpha - AlphaTestRef.x);
#			endif
#			if defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float2 grayscaleBaseScale = pow(PropertyColor.xw, 1.0 / 2.2);
#				if defined(VC)
	grayscaleBaseScale *= input.Color.xw;
#				endif
	float2 membraneGrayscaleScale =
		grayscaleBaseScale * input.EyeVector.ww;
	float4 baseTexColor =
		TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy);
	float4 baseColor = baseTexColor;
#			endif
#			if defined(ALPHA_TEST) && !(defined(GRAYSCALE_TO_COLOR) && (defined(GRAYSCALE_TO_ALPHA) || defined(IGNORE_TEX_ALPHA)))
	float membraneAlpha =
		TexNoiseSampler.Sample(
						   SampNoiseSampler,
						   input.TexCoord0.zw)
			.w;
#				if defined(VC)
	membraneAlpha *= vertexColor.w;
#				endif
	clip(membraneAlpha - AlphaTestRef.x);
#			endif
#		endif

#		if !defined(MEMBRANE)
	float4 baseTexColor = 1.0.xxxx;
	float4 baseColor = 1.0.xxxx;
#			if defined(PARTICLE_DISTORTION)
	float2 distortion =
		TexNormalDistortionSampler.Sample(
									  SampNormalDistortionSampler,
									  input.TexCoord0.zw)
				.xy *
			2.0 -
		1.0;
	float distortionScale = input.ParticlePosition.y * EnvmapScale_row0.x;
	float4 distortedTexCoord =
		distortion.xyxy * distortionScale + input.TexCoord0.zwxy;
	baseTexColor =
		TexBaseSampler.Sample(SampBaseSampler, distortedTexCoord.xy);
#				if defined(GRAYSCALE_TO_COLOR)
	baseTexColor.y = pow(baseTexColor.y, 1.0 / 2.2);
#				endif
	float4 distortionMaskColor =
		TexEffectMaskSampler.Sample(
			SampEffectMaskSampler,
			distortedTexCoord.zw);
	baseTexColor *= distortionMaskColor;
	baseColor *= baseTexColor;
#			elif defined(TEXTURE) && !(defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA))
#				if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS) && defined(ENVCUBE_RAIN)
	baseTexColor = DropTexture(input.TexCoord0.xy);
#				else
	baseTexColor = TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy);
#				endif
	baseColor *= baseTexColor;
#			endif
#		endif

#		if defined(RGB_FALLOFF)
	baseColor.xyz *= input.TexCoord0.zzz;
#		endif
#		if defined(FALLOFF)
	baseColor.w *= input.TexCoord0.z;
#		endif
#		if !defined(MEMBRANE)
	float4 baseColorMul = BaseColor;
#			if defined(VC)
	baseColorMul *= vertexColor;
#			endif
	baseColor = baseColorMul * baseColor;
#		endif

#		if defined(SOFT)
	float depth =
		TexDepthSampler.Load(int3(input.Position.xy, 0)).x;
#			if defined(ENVMAP) && defined(VC) && defined(TEXTURE) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	depth =
		(1.0 - depth) * CameraData_row0.z + CameraData_row0.y;
	float depthNear =
		CameraData_row0.y * CameraData_row0.z + CameraData_row0.y;
	float2 depthScale = float2(
		LightingInfluence.y / depth,
		LightingInfluence.y / depthNear);
	float depthFade = saturate(depthScale.x - input.ParticlePosition.z);
	float nearFade = saturate(input.ParticlePosition.z - depthScale.y);
#			elif (defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && (!defined(LIGHTING) || !defined(VC) || defined(PARTICLE_DISTORTION) || (defined(ENVMAP) && defined(ADDBLEND)))) || (!defined(LIGHTING) && ((!defined(TEXTURE) && (defined(GRAYSCALE_TO_COLOR) || defined(GRAYSCALE_TO_ALPHA))) || (defined(VC) && defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR))))
	float depthFar =
		(1.0 - depth) * CameraData_row0.z + CameraData_row0.y;
	float depthScaleFar = LightingInfluence.y / depthFar;
	float depthNear =
		CameraData_row0.y * CameraData_row0.z + CameraData_row0.y;
	float depthScaleNear = LightingInfluence.y / depthNear;
	float depthFade = saturate(depthScaleFar - input.ParticlePosition.z);
	float nearFade = saturate(input.ParticlePosition.z - depthScaleNear);
#			elif (defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR)) || (defined(VC) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && !defined(TEXTURE))
	float depthFar =
		(1.0 - depth) * CameraData_row0.z + CameraData_row0.y;
	float depthNear =
		CameraData_row0.y * CameraData_row0.z + CameraData_row0.y;
	float2 depthScale = float2(
		LightingInfluence.y / depthFar,
		LightingInfluence.y / depthNear);
	float depthFade = saturate(depthScale.x - input.ParticlePosition.z);
	float nearFade = saturate(input.ParticlePosition.z - depthScale.y);
#			elif defined(PARTICLE_DISTORTION) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float depthFar =
		(1.0 - depth) * CameraData_row0.z + CameraData_row0.y;
	float depthScaleFar = LightingInfluence.y / depthFar;
	float depthNear =
		CameraData_row0.y * CameraData_row0.z + CameraData_row0.y;
	float depthScaleNear = LightingInfluence.y / depthNear;
	float depthFade = saturate(depthScaleFar - input.ParticlePosition.z);
	float nearFade = saturate(input.ParticlePosition.z - depthScaleNear);
#			else
	float depthFar =
		(1.0 - depth) * CameraData_row0.z + CameraData_row0.y;
	float depthNear =
		CameraData_row0.y * CameraData_row0.z + CameraData_row0.y;
	float2 depthScale = LightingInfluence.yy / float2(depthFar, depthNear);
	float depthFade = saturate(depthScale.x - input.ParticlePosition.z);
	float nearFade = saturate(input.ParticlePosition.z - depthScale.y);
#			endif
	nearFade = smoothstep(0.075, 0.5, nearFade);
#			if defined(GRAYSCALE_TO_COLOR) || defined(GRAYSCALE_TO_ALPHA)
	float softFade = depthFade * nearFade;
	baseColor.w *= softFade;
#			else
	baseColor.w *= depthFade * nearFade;
#			endif
#		endif

#		if defined(GRAYSCALE_TO_COLOR) || defined(GRAYSCALE_TO_ALPHA)
#			if defined(MEMBRANE)
#				if defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR)
	float grayscaleBaseAlpha = pow(PropertyColor.w, 1.0 / 2.2);
#					if defined(VC)
	grayscaleBaseAlpha *= input.Color.w;
#					endif
#				elif defined(ALPHA_TEST) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && defined(VC) && !defined(IGNORE_TEX_ALPHA)
	float grayscaleBaseColorX =
		pow(PropertyColor.x, 1.0 / 2.2) * input.Color.x;
#				elif !defined(GRAYSCALE_TO_ALPHA) && !(defined(GRAYSCALE_TO_COLOR) && defined(IGNORE_TEX_ALPHA))
	float4 grayscaleBaseColor = pow(PropertyColor, 1.0 / 2.2);
#					if defined(VC)
	grayscaleBaseColor =
		pow(vertexColor, 1.0 / 2.2) * grayscaleBaseColor;
#					endif
#				endif
#			elif defined(VC) && defined(ENVMAP) && defined(TEXTURE) && defined(SOFT) && defined(LIGHTING) && defined(ADDBLEND) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA)
	float4 grayscaleBaseColor = input.Color;
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(PARTICLE_DISTORTION) && !defined(SOFT) && defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR) && (defined(LIGHTING) || defined(MULTBLEND))
	float4 grayscaleBaseColor = vertexColor;
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(PARTICLE_DISTORTION) && defined(SOFT) && (defined(ADDBLEND) || defined(LIGHTING)) && defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR)
	float4 grayscaleBaseColor = vertexColor;
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(PARTICLE_DISTORTION) && defined(SOFT) && !defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA)
	float4 grayscaleBaseColor = vertexColor;
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(PARTICLE_DISTORTION) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float4 grayscaleBaseColor = 1.0.xxxx;
	grayscaleBaseColor.xw = pow(
		particleGrayscaleVertexColor,
		1.0 / 2.2);
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(PARTICLE_DISTORTION)
	float4 grayscaleBaseColor = input.Color;
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(ENVMAP) && defined(TEXTURE) && defined(SOFT) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float4 grayscaleBaseColor = 1.0.xxxx;
	grayscaleBaseColor.xw = pow(
		compositionVertexColor,
		float2(1.0 / 2.2, 2.0 / 5.0));
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(ENVMAP) && defined(TEXTURE) && !defined(SOFT) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	float4 compositionVertexColor = pow(
		input.Color,
		float4(2.2, 1.0, 1.0 / 2.2, 2.2));
	float4 grayscaleBaseColor =
		pow(compositionVertexColor, 1.0 / 2.2);
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && defined(SOFT) && defined(LIGHTING) && defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && !defined(TEXTURE)
	float4 grayscaleBaseColor = pow(vertexColor, 2.0 / 5.0);
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			elif defined(VC) && ((defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA) && (!defined(SOFT) || defined(LIGHTING))) || (defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && defined(SOFT) && defined(LIGHTING)))
#				if defined(SOFT) && defined(LIGHTING)
	float4 grayscaleBaseColor = grayscaleVertexColor;
#				else
	float4 grayscaleBaseColor = pow(vertexColor, 1.0 / 2.2);
#				endif
	grayscaleBaseColor *= pow(BaseColor, 1.0 / 2.2);
#			else
	float4 grayscaleBaseColor = pow(BaseColor, 1.0 / 2.2);
#				if defined(VC)
#					if defined(SOFT) && !defined(LIGHTING)
#						if defined(GRAYSCALE_TO_COLOR)
	grayscaleBaseColor.x *= input.Color.x;
#						endif
#						if defined(GRAYSCALE_TO_ALPHA)
	grayscaleBaseColor.w *= input.Color.w;
#						endif
#					elif defined(GRAYSCALE_TO_ALPHA) && !defined(GRAYSCALE_TO_COLOR) && !defined(SOFT)
	grayscaleBaseColor *= vertexColor;
#					elif defined(SOFT) && defined(LIGHTING)
	grayscaleBaseColor *= grayscaleVertexColor;
#					elif defined(MULTBLEND) && defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && !defined(SOFT)
	grayscaleBaseColor =
		pow(
			vertexColor,
			float4(1.0, 1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2)) *
		grayscaleBaseColor;
#					else
	grayscaleBaseColor =
		pow(vertexColor, 1.0 / 2.2) * grayscaleBaseColor;
#					endif
#				endif
#			endif
#		endif
#		if defined(GRAYSCALE_TO_COLOR)
#			if defined(MEMBRANE)
#				if defined(GRAYSCALE_TO_ALPHA)
	float grayscaleColorScale = membraneGrayscaleScale.x;
#				elif defined(IGNORE_TEX_ALPHA)
	float grayscaleColorScale = membraneGrayscaleColorScale;
#				elif defined(ALPHA_TEST) && defined(VC)
	float grayscaleColorScale =
		grayscaleBaseColorX * input.EyeVector.w;
#				else
	float grayscaleColorScale =
		grayscaleBaseColor.x * input.EyeVector.w;
#				endif
#			elif defined(PARTICLE_DISTORTION)
	float grayscaleColorScale = grayscaleBaseColor.x;
#			else
	float grayscaleColorScale =
		grayscaleBaseColor.x * input.TexCoord0.z;
#			endif
#			if defined(SOFT)
	grayscaleColorScale *= softFade;
#			endif
#		endif
#		if defined(GRAYSCALE_TO_ALPHA)
#			if defined(MEMBRANE)
#				if !defined(GRAYSCALE_TO_COLOR)
	float grayscaleAlphaScale =
		grayscaleBaseAlpha * input.EyeVector.w;
#				else
	float grayscaleAlphaScale = membraneGrayscaleScale.y;
#				endif
#			elif defined(PARTICLE_DISTORTION)
	float grayscaleAlphaScale = grayscaleBaseColor.w;
#			else
	float grayscaleAlphaScale =
		grayscaleBaseColor.w * input.TexCoord0.z;
#			endif
#		endif
#		if !defined(MEMBRANE) && !defined(PARTICLE_DISTORTION) && ((defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)) || (!defined(TEXTURE) && defined(GRAYSCALE_TO_COLOR)))
#			if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS) && defined(ENVCUBE_RAIN)
	baseTexColor = DropTexture(input.TexCoord0.xy);
#			else
	baseTexColor = TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy);
#			endif
#		endif
#		if defined(GRAYSCALE_TO_COLOR)
#			if defined(PARTICLE_DISTORTION)
	float grayscaleColor = baseTexColor.y;
#			else
	float grayscaleColor = pow(baseTexColor.y, 1.0 / 2.2);
#			endif
	baseColor.xyz =
		TexGrayscaleSampler.Sample(
							   SampGrayscaleSampler,
							   float2(grayscaleColor, grayscaleColorScale))
			.xyz;
#			if !defined(MEMBRANE)
	baseColor.xyz *=
		BaseColorScale.x;
#			endif
#		endif
#		if defined(GRAYSCALE_TO_ALPHA)
#			if !defined(MEMBRANE)
	grayscaleAlphaScale *= pow(PropertyColor.w, 1.0 / 2.2);
#			endif
#			if defined(SOFT) && !defined(PARTICLE_DISTORTION)
	grayscaleAlphaScale *= softFade;
#			endif
#			if !defined(TEXTURE) && !defined(GRAYSCALE_TO_COLOR)
#				if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS) && defined(ENVCUBE_RAIN)
	baseTexColor = DropTexture(input.TexCoord0.xy);
#				else
	baseTexColor = TexBaseSampler.Sample(SampBaseSampler, input.TexCoord0.xy);
#				endif
#			endif
	baseColor.w =
		TexGrayscaleSampler.Sample(
							   SampGrayscaleSampler,
							   float2(baseTexColor.w, grayscaleAlphaScale))
			.w;
#			if defined(SOFT) && defined(PARTICLE_DISTORTION)
	baseColor.w *= softFade;
#			endif
#		endif

#		if defined(MEMBRANE)
	float membraneDot = dot(membraneNormal, input.EyeVector.xyz);
	float membraneColorMul =
		pow(saturate(1.0 - membraneDot), MembraneVars.x);
	float4 membraneColor = membraneColorMul * MembraneRimColor;
	baseColor.w += membraneColor.w;
#			if defined(GRAYSCALE_TO_COLOR)
	baseColor.xyz =
		baseColor.xyz * MembraneVars.z +
		membraneColor.xyz * membraneColor.www;
#			elif defined(GRAYSCALE_TO_ALPHA)
	baseColor.xyz =
		baseColorMul.xyz * baseColor.xyz +
		membraneColor.xyz * membraneColor.www;
#			else
	baseColor.xyz =
		membraneColor.xyz * membraneColor.www + baseColor.xyz;
#			endif
#		endif

#		if defined(ENVMAP)
	float3 normalColor =
		TexNormalDistortionSampler.Sample(
									  SampNormalDistortionSampler,
									  input.TexCoord0.xy)
			.xyw;
	float2 normalXY = normalColor.xy * 2.0 - 1.0;
	float normalZ = sqrt(1.0 - min(dot(normalXY, normalXY), 1.0));
	float3 worldNormal = normalize(
		input.Tangent * normalXY.x +
		input.Bitangent * normalXY.y +
		input.Normal * normalZ);
	float reflectionDot = dot(worldNormal, input.EyeVector.xyz);
	reflectionDot *= 2.0;
	float3 reflection =
		reflectionDot * worldNormal - input.EyeVector.xyz;
	reflection = -reflection;
	float3 envmapColor =
		TexEnvmapSampler.Sample(SampEnvmapSampler, reflection).xyz;
#			if defined(FO4_EFFECT_GLASS)
	const float3 authoredReflection = envmapColor;
	FO4EffectGlass::Current = FO4EffectGlass::GetSurface(worldNormal, input.EyeVector.xyz,
#				if !defined(IGNORE_TEX_ALPHA)
		FO4_EFFECT_BASE_TEXTURE_ALPHA *
#				endif
			PropertyColor.w,
		input.Position.xy);
	output.Blocked = 0.0;
	if (FO4EffectGlass::Current.active)
		envmapColor = 0.0;
#			endif
	envmapColor *= EnvmapScale_row0.x;
	envmapColor *= normalColor.z;
	envmapColor *=
		TexEffectMaskSampler.Sample(
								SampEffectMaskSampler,
								input.TexCoord0.xy)
			.x;
#			if defined(GRAYSCALE_TO_COLOR) || defined(GRAYSCALE_TO_ALPHA)
	baseColor.xyz = baseColor.xyz + envmapColor;
#			else
	baseColor.xyz += envmapColor;
#			endif
#		endif

#		if defined(FO4_PRESET_VOLUMETRIC_FOG)
	// FO4: the grayscale lookup has already folded in property alpha and the soft fade.
	if (FO4SharedData::PresetMaterials)
		baseColor.w = saturate(baseColor.w * SharedData::enbSettings.VolumetricFogOpacity);
#		endif
#		if defined(FO4_EFFECT_EARLY_ALPHA_TEST)
	// Light only pixels that survive the alpha test.
	FO4_EFFECT_ALPHA_TEST_REF
	FO4_EFFECT_ALPHA_TEST_TEXTURE
#			if !defined(PIPBOY_SCREEN)
	float opacity = baseColor.w;
#				if !defined(GRAYSCALE_TO_ALPHA)
	opacity *= PropertyColor.w;
#				endif
#				if defined(FO4_EFFECT_GLASS)
	opacity += FO4EffectGlass::Current.reflectance;
#				endif
	// Zero opacity contributes nothing; return keeps any depth write.
	[branch] if (opacity == 0.0 && (Permutation::ExtraShaderDescriptor & Permutation::ExtraFlags::SourceAlphaBlend))
	{
		output.Color = 0.0;
		return output;
	}
#			endif
#		endif

#		if defined(MEMBRANE)
	float3 lightColor = baseColor.xyz;
	float alpha = baseColor.w;
#		else
	float3 propertyColor = PropertyColor.xyz;
#			if defined(LIGHTING)
	propertyColor = GetLightingColor(input.MSPosition
#				if defined(FO4_EFFECT_LIGHTING)
		,
		input.Position.xyz
#				endif
	);
#				if defined(LIGHT_LIMIT_FIX)
	uint lightCount = 0;
	[branch] if (FO4LightLimitFix::UseClusteredLights())
	{
		float3 viewPosition = FO4Forward::ViewPosition(input.Position.xyz, FirstPersonClipToView);
		float3 localLights = FO4LightLimitFix::GetEffectLighting(viewPosition, FrameBuffer::ViewToWorld(viewPosition), input.Position.xy, lightCount);
#					ifdef FO4_PRESET_PARTICLE
		if (FO4SharedData::PresetMaterials)
			localLights *= SharedData::enbSettings.ParticlePointLightingInfluence;
#					endif
		propertyColor += localLights;
	}
#				endif
#			endif
#			if defined(FO4_EFFECT_FALLOFF_SHADOW) || defined(FO4_PRESET_VOLUMETRIC_FOG)
	// Only one eight-sample ray, even when the stock falloff and preset both request it.
	bool shadeVolume = false;
#				if defined(FO4_EFFECT_FALLOFF_SHADOW)
	shadeVolume = LightingInfluence.x == 1.0 && WorldShadow::Active();
#				endif
#				if defined(FO4_PRESET_VOLUMETRIC_FOG)
	if (FO4SharedData::PresetMaterials)
		shadeVolume = SharedData::enbSettings.VolumetricFogEnableShadows;
#				endif
	float3 volumePosition = 0.0;
#				if defined(FO4_PRESET_VOLUMETRIC_FOG)
	[branch] if (shadeVolume || (FO4SharedData::PresetMaterials && SharedData::enbSettings.VolumetricFogEnableLighting))
#				else
	[branch] if (shadeVolume)
#				endif
		volumePosition = FO4Forward::WorldPosition(input.Position.xyz);
	float volumeShadow = 1.0;
	[branch] if (shadeVolume)
		volumeShadow = FO4EffectLighting::GetViewRayShadow(volumePosition, input.Position.xy, depth);
#			endif
#			if defined(FO4_PRESET_VOLUMETRIC_FOG)
	[branch] if (FO4SharedData::PresetMaterials)
	{
		float3 scale = SharedData::enbSettings.VolumetricFogIntensity * SharedData::enbSettings.VolumetricFogColorFilter;
		float curve = SharedData::enbSettings.VolumetricFogCurve;
		[branch] if (SharedData::enbSettings.VolumetricFogEnableLighting)
		{
			float3 tint = BaseColor.xyz / max(max(max(BaseColor.x, BaseColor.y), BaseColor.z), 1.0);
			float3 light = ShadowSampling::GetDirectionalLighting() * volumeShadow + ShadowSampling::GetAmbientLighting(volumePosition);
			baseColor.xyz = pow(max(tint * baseTexColor.xyz, 0.0), curve) * light * scale * 0.5;
			// Scene light replaces the authored light, regardless of LightingInfluence.
			propertyColor = 1.0;
		}
		else
		{
			float shade = lerp(1.0 - SharedData::enbSettings.VolumetricFogShadowAmount, 1.0, volumeShadow);
			baseColor.xyz = pow(max(baseColor.xyz, 0.0), curve) * shade * scale;
		}
	}
#			endif
	float3 propertyBaseColor = propertyColor;
	propertyBaseColor *= baseColor.xyz;
	float3 lightColor = lerp(
		FO4_EFFECT_UNLIT(baseColor.xyz, propertyColor),
		propertyBaseColor,
		LightingInfluence.xxx);
	float alpha = baseColor.w;
#			if !defined(GRAYSCALE_TO_ALPHA)
	alpha *= PropertyColor.w;
#			endif
#		endif

#		if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS)
#			if defined(ENVCUBE_RAIN)
	if (FO4SharedData::PresetDropEnabled) {
		lightColor *= FO4SharedData::PresetDrops;
		if (FO4SharedData::PresetRefraction > 0.0)
			lightColor += DropOffset(input.Position.xy, alpha, FO4SharedData::PresetRefraction);
		alpha *= 1.0 - FO4SharedData::PresetDropTransparency;
	}
#			elif defined(FO4_PRESET_PARTICLE)
	if (FO4SharedData::PresetMaterials)
		lightColor *= SharedData::enbSettings.ParticleIntensity;
#			endif
#			if defined(ADDBLEND) && !defined(LIGHTING) && !defined(MEMBRANE) && !defined(PIPBOY_SCREEN) && !defined(WEATHER) && !defined(PARTICLE_DISTORTION)
#				if defined(GRAYSCALE_TO_COLOR) && defined(GRAYSCALE_TO_ALPHA)
	if (FO4SharedData::PresetMaterials) {
		if (SharedData::enbSettings.FireCurve != 1.0)
			lightColor = pow(max(lightColor, 0.0), SharedData::enbSettings.FireCurve);
		lightColor *= SharedData::enbSettings.FireIntensity;
	}
#				elif defined(SOFT) && defined(TEXTURE) && !defined(GRAYSCALE_TO_COLOR) && !defined(GRAYSCALE_TO_ALPHA) && !defined(IGNORE_TEX_ALPHA)
	if (FO4SharedData::PresetMaterials) {
		if (SharedData::enbSettings.LightSpriteCurve != 1.0)
			lightColor = pow(max(lightColor, 0.0), SharedData::enbSettings.LightSpriteCurve);
		lightColor *= SharedData::enbSettings.LightSpriteIntensity;
	}
#				endif
#			endif
#		endif
#		if defined(FO4_EFFECT_FALLOFF_SHADOW)
#			if defined(FO4_PRESET_VOLUMETRIC_FOG)
	if (shadeVolume && !FO4SharedData::PresetMaterials)
#			else
	if (shadeVolume)
#			endif
		lightColor = FO4EffectLighting::GetLightingShadow(lightColor, volumePosition, volumeShadow);
#		endif

#		if defined(ADDBLEND)
#			if defined(PIPBOY_SCREEN)
	float addBlendFade = 1.0 - input.FogParam.w;
	float3 blendedColor = lightColor * addBlendFade;
#			else
	float3 blendedColor = lightColor * (1.0 - input.FogParam.www);
#			endif
#		elif defined(MULTBLEND)
	float3 blendedColor = lerp(
		lightColor,
		1.0.xxx,
		saturate(1.5 * input.FogParam.w).xxx);
	blendedColor = lerp(1.0.xxx, blendedColor, alpha.xxx);
#		else
	float3 blendedColor = lerp(
		lightColor,
		FO4_FOG_FORWARD_COLOR(input.FogParam.xyz, input.Position.xyz),
		input.FogParam.www);
#		endif

	float4 finalColor = float4(blendedColor, alpha);
#		if !defined(PREMULTIPLY_ALPHA) && !defined(PIPBOY_SCREEN)
	output.Color = finalColor;
#		endif

#		if !defined(MEMBRANE) && !defined(FO4_EFFECT_EARLY_ALPHA_TEST)
	FO4_EFFECT_ALPHA_TEST_REF
#		endif
#		if defined(PIPBOY_SCREEN)
	float4 pipboyColor;
	if (PipboyParams.y == 0.0) {
		pipboyColor = pow(
			TexPipboySampler.Sample(
				SampPipboySampler,
				input.TexCoord0.xy),
			2.2);
	} else {
		pipboyColor =
			TexPipboySampler.Sample(
				SampPipboySampler,
				input.TexCoord0.xy);
	}
#			if defined(ADDBLEND)
	pipboyColor.xyz *= PipboyParams.w;
	pipboyColor.xyz =
		lightColor * addBlendFade + pipboyColor.xyz;
#			else
	pipboyColor.xyz =
		pipboyColor.xyz * PipboyParams.w + finalColor.xyz;
#			endif
	bool scalePipboyColor = PipboyParams.x != 0.0;
	float4 scaledPipboyColor = pipboyColor * BaseColor.w;
	finalColor =
		scalePipboyColor ? scaledPipboyColor : pipboyColor;
	finalColor.w *= PipboyParams.z;
#		endif
#		if !defined(FO4_EFFECT_EARLY_ALPHA_TEST)
	FO4_EFFECT_ALPHA_TEST_TEXTURE
#		endif
#		if defined(PREMULTIPLY_ALPHA)
#			if defined(PIPBOY_SCREEN)
	finalColor.xyz *= finalColor.w;
#			else
	finalColor.xyz *= alpha;
#			endif
	output.Color = finalColor;
#		elif defined(PIPBOY_SCREEN)
	output.Color = finalColor;
#		endif
#		if defined(FO4_EFFECT_GLASS)
	[branch] if (FO4EffectGlass::Current.active)
	{
		output.Color.xyz = FO4EffectGlass::Compose(baseColor.xyz, lightColor, saturate(alpha),
			FO4EffectGlass::GetReflection(authoredReflection, propertyColor),
			FO4_FOG_FORWARD_COLOR(input.FogParam.xyz, input.Position.xyz), input.FogParam.w, output.Blocked.xyz);
	}
	else if (FO4EffectGlass::IsGlassDraw())
		output.Color.xyz = FO4EffectGlass::ComposeStock(output.Color, output.Blocked.xyz);
#		endif
#		if defined(LIGHTING) && defined(LIGHT_LIMIT_FIX) && defined(LLFDEBUG) && !defined(MEMBRANE)
	if (SharedData::lightLimitFixSettings.EnableLightsVisualisation) {
		if (SharedData::lightLimitFixSettings.LightsVisualisationMode == 0) {
			output.Color.xyz = Color::TurboColormap(0.0);
		} else if (SharedData::lightLimitFixSettings.LightsVisualisationMode == 1) {
			output.Color.xyz = Color::TurboColormap(0.0);
		} else {
			output.Color.xyz = Color::TurboColormap((float)lightCount / MAX_CLUSTER_LIGHTS);
		}
	}
#		endif
#	endif
	return output;
}
#endif

#ifdef BSEFFECT_VS_SOURCE
#	include "FO4/RealRainConsumer.hlsli"
#	if defined(ENVCUBE_RAIN) || defined(ENVCUBE_SNOW)
#		define WEATHER
#	endif
#	if defined(SKINNED)
#		define COMPOSED_VERTEX_INPUT
#	endif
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
	float4 FogDistanceAndLowHeightRamps;
	float4 FogColor0;
	float4 FogColor1;
	float4 FogColor2;
	float4 FogColor3;
	float4 FogHeightRamps;
};
#	ifdef ENVCUBE_SNOW
cbuffer PerWeather : register(b0)
{
	float4 ScaleAdjust;  // Snow particle scale.
};
#	endif
#	if (defined(FALLOFF) || defined(RGB_FALLOFF)) && !defined(MEMBRANE)
cbuffer PerTechnique : register(b1)
{
	float4 PerMaterial[3];
};
#	elif defined(SOFT) && !defined(MEMBRANE)
cbuffer PerTechnique : register(b1)
{
	float4 PerMaterial[2];
};
#	elif defined(TEXTURE) && !defined(MEMBRANE)
cbuffer PerTechnique : register(b1)
{
	float4 TexcoordOffset[1];
#		define PerMaterial TexcoordOffset
};
#	endif
cbuffer PerGeometry : register(b2)
{
	row_major float4x4 WorldViewProj;
#	ifdef MERGE_INSTANCED
#		if defined(NORMALS)
	row_major float3x4 World;
	float4 World_row3[6];
#		else
	row_major float3x4 WorldViewProj_row4;
	float4 WorldViewProj_row7[6];
#		endif
#		if defined(NORMALS) && defined(FALLOFF)
	float4 World_row9;
	float4 World_row10[10];
#		elif defined(NORMALS)
	float4 EyePosition;
	float4 EyePosition_row1[10];
#		else
	float4 WorldViewProj_row13;
	float4 WorldViewProj_row14[10];
#		endif
#		if defined(NORMALS) || defined(TEXTURE) || defined(ENVMAP) || defined(VC)
	uint4 VertexAttribOffsets1;
#		else
	uint4 WorldViewProj_row24;
#		endif
	uint4 VertexAttribOffsets2;  // Instance vertex attribute offsets.
#	elif defined(MEMBRANE)
	float4 WorldViewProj_row4[9];  // Unread padding.
	float4 EyePosition_row0;
	float4 EyePosition_row1;  // Unread padding.
	float4 EyePosition_row2;  // Membrane geometry parameters.
#	elif defined(WEATHER)
#		if defined(FALLOFF) || defined(ENVMAP)
	row_major float3x4 World;
	float4 World_row3[6];
#		else
	row_major float3x4 WorldViewProj_row4;
	float4 WorldViewProj_row7[6];
#		endif
#		if defined(FALLOFF)
	float4 World_row9;
	float4 World_row10[2];
#		elif defined(ENVMAP)
	float4 EyePosition;
	float4 EyePosition_row1[2];
#		else
	float4 WorldViewProj_row13;
	float4 WorldViewProj_row14[2];
#		endif
	float4 EnvcubeParticleOffset_RotationOffset;  // Weather particle and rotation offsets.
	float4 EnvcubeCameraOffset_Alpha;             // Weather volume center and alpha.
	float4 EnvcubeSize_row0;                      // Weather particle size.
#		if defined(ENVCUBE_SNOW)
	float4 EnvcubeSize_row1;
#		else
	float4 EnvcubeVelocity;
#		endif
	row_major float4x4 OcclusionWorldViewProj;  // Weather occlusion transform.
#	elif defined(FALLOFF) || defined(RGB_FALLOFF)
#		if !defined(SKINNED) || defined(ENVMAP)
	row_major float3x4 World;
#		else
	row_major float3x4 ModelView;
#		endif
#	elif defined(ENVMAP)
	row_major float3x4 World;
	float4 World_row3[6];  // Unread padding.
#		if defined(SKINNED)
	float4 World_row9;
#		else
	float4 EyePosition;
#		endif
#	endif
#	if defined(ENVMAP) && defined(PIPBOY_SCREEN) && (defined(FALLOFF) || defined(RGB_FALLOFF))
	float4 World_row3[6];  // Unread padding.
	float4 EyePosition_row0;
#	endif
};
#	ifdef SKINNED
cbuffer PerSkin : register(b10)
{
	float4 BoneData[180];
};
#	endif
#	ifdef INDEXED_TEXTURE
cbuffer IndexedTextureData : register(b11)
{
	float4 IndexedTextureTransforms[128];
};
#	endif
#	ifdef MERGE_INSTANCED
ByteAddressBuffer VertexData : register(t8);
ByteAddressBuffer VertexIndices : register(t9);
ByteAddressBuffer InstanceIndices : register(t10);
struct InstanceTransform
{
	float4 Basis[3];
	float4 TranslateScale;
	float4 Tint;
};
StructuredBuffer<InstanceTransform> InstanceTransforms : register(t11);
struct VSMergedInput
{
	uint VertexId: SV_VertexID;
};
uint PackedIndexOffset(uint element)
{
	return mad(-2, element & 1, element * 2);
}
uint SelectPackedIndex(uint packed, uint element)
{
	uint parity = element & 1;
	return (packed & 0xFFFF) * (1 - parity) +
	       (packed >> 16) * parity;
}
float2 UnpackHalf2(uint packed)
{
	return float2(f16tof32(packed), f16tof32(packed >> 16));
}
float4 UnpackUnorm4(uint packed)
{
	return float4(
		(packed & 0xFF) / 255.0,
		((packed >> 8) & 0xFF) / 255.0,
		((packed >> 16) & 0xFF) / 255.0,
		(packed >> 24) / 255.0);
}
#	endif
struct VSInput
{
	float4 Position: POSITION0;
#	ifdef TEXTURE
	float2 TexCoord: TEXCOORD0;
#	endif
#	ifdef ENVCUBE_SNOW
	float4 WeatherData: TEXCOORD1;
#	elif defined(ENVCUBE_RAIN)
	float4 WeatherData: TEXCOORD1;
#	endif
#	if defined(NORMALS) && !defined(WEATHER)
	float4 Normal: NORMAL0;
#	endif
#	if defined(ENVMAP) && !defined(WEATHER)
	float4 Binormal: BINORMAL0;
#	endif
#	ifdef PARTICLES
	float ParticleData: TEXCOORD2;
#	endif
#	ifdef VC
	float4 Color: COLOR0;
#	endif
#	ifdef SKINNED
	float4 BlendWeight: BLENDWEIGHT0;
	float4 BlendIndices: BLENDINDICES0;
#	endif
};
struct VSOutput
{
	float4 Position: SV_POSITION0;
	float4 TexCoord: TEXCOORD0;
#	if defined(ENVMAP) || defined(PIPBOY_SCREEN) || defined(MEMBRANE)
	float4 EyeVector: TEXCOORD4;
#	endif
#	ifdef WEATHER
	float4 WeatherCoord: TEXCOORD3;
#	endif
#	ifdef FO4_REAL_RAIN
	float4 RaindropData: TEXCOORD2;
#	endif
#	ifdef ENVMAP
	float3 Tangent: TEXCOORD7;
	float3 Bitangent: TEXCOORD8;
	float3 Normal: TEXCOORD9;
#	endif
#	ifdef VC
	float4 Color: COLOR0;
#	endif
	float4 FogParam: COLOR1;
#	if defined(PIPBOY_SCREEN) || (defined(MEMBRANE) && defined(NORMALS))
	float3 EffectNormal: TEXCOORD1;
#	endif
#	if defined(SKINNED) && defined(MEMBRANE) && !defined(NORMALS)
	float3 MembraneTangentX: TEXCOORD1;
	float3 MembraneTangentY: TEXCOORD2;
	float3 MembraneTangentZ: TEXCOORD3;
#	endif
#	ifdef LIGHTING
	float3 MSPosition: TEXCOORD6;
#	endif
#	if defined(PARTICLES) || defined(SOFT)
	float3 ParticlePosition: TEXCOORD5;
#	endif
};
#	ifdef SKINNED
float3x4 BoneMatrix(int row, float3 origin)
{
	return float3x4(
		BoneData[row] - float4(0.0, 0.0, 0.0, origin.x),
		BoneData[row + 1] - float4(0.0, 0.0, 0.0, origin.y),
		BoneData[row + 2] - float4(0.0, 0.0, 0.0, origin.z));
}
float3 TransformPoint(float3x4 transform, float4 value)
{
	return float3(
		dot(value, transform[0]),
		dot(value, transform[1]),
		dot(value, transform[2]));
}
float3 TransformAxis(float3x4 transform, float3 axis)
{
	return normalize(float3(
		dot(axis, transform[0].xyz),
		dot(axis, transform[1].xyz),
		dot(axis, transform[2].xyz)));
}
#	endif
#	ifdef MERGE_INSTANCED
VSOutput main(VSMergedInput merged)
#	else
VSOutput main(VSInput input)
#	endif
{
#	ifdef MERGE_INSTANCED
	VSInput input;
	uint vertexElement = merged.VertexId + VertexAttribOffsets2.z;
	uint vertexIndex = SelectPackedIndex(
		VertexIndices.Load(PackedIndexOffset(vertexElement)), vertexElement);
	uint instanceElement = vertexElement / (VertexAttribOffsets2.y * 3);
	uint instanceIndex = SelectPackedIndex(
		InstanceIndices.Load(PackedIndexOffset(instanceElement)),
		instanceElement);
	InstanceTransform instance = InstanceTransforms[instanceIndex];
	float3x3 instanceBasis = float3x3(
		instance.Basis[0].xyz, instance.Basis[1].xyz, instance.Basis[2].xyz);
	uint vertexBase = vertexIndex * VertexAttribOffsets2.x;
	uint2 packedPosition = VertexData.Load2(vertexBase);
	float4 vertexPosition = float4(
		UnpackHalf2(packedPosition.x), UnpackHalf2(packedPosition.y));
	input.Position = float4(
		instance.TranslateScale.w *
				mul(vertexPosition.xyz, instanceBasis) +
			instance.TranslateScale.xyz,
		vertexPosition.w);
#		ifdef TEXTURE
	input.TexCoord = UnpackHalf2(
		VertexData.Load(vertexBase + VertexAttribOffsets1.z));
#		endif
#		ifdef NORMALS
	uint packedNormal =
		VertexData.Load(vertexBase + VertexAttribOffsets1.x);
	uint3 normalBytes = uint3(
		packedNormal & 0xFF,
		(packedNormal >> 8) & 0xFF,
		(packedNormal >> 16) & 0xFF);
	float3 mergedNormal;
	mergedNormal.x =
		normalBytes.x * (2.0 / 255.0) - 1.0;
	mergedNormal.yz =
		(float2)normalBytes.yz * (2.0 / 255.0) - 1.0;
#			ifdef ENVMAP
	float mergedNormalW =
		(packedNormal >> 24) * (2.0 / 255.0) - 1.0;
#			endif
#		endif
#		ifdef ENVMAP
	uint packedBinormal =
		VertexData.Load(vertexBase + VertexAttribOffsets1.y);
	float mergedBinormalW =
		(packedBinormal >> 24) * (2.0 / 255.0) - 1.0;
	uint3 binormalBytes = uint3(
		packedBinormal & 0xFF,
		(packedBinormal >> 8) & 0xFF,
		(packedBinormal >> 16) & 0xFF);
	float3 mergedBinormal;
	mergedBinormal.x =
		binormalBytes.x * (2.0 / 255.0) - 1.0;
	mergedBinormal.yz =
		(float2)binormalBytes.yz * (2.0 / 255.0) - 1.0;
#		endif
#		ifdef VC
	float4 packedColor = UnpackUnorm4(
		VertexData.Load(vertexBase + VertexAttribOffsets1.w));
	float instanceTint = InstanceTransforms[instanceIndex].Tint.x;
	input.Color = float4(packedColor.xyz * instanceTint, packedColor.w);
#		endif
#	endif
	VSOutput output;
#	ifdef WEATHER
#		ifdef ENVCUBE_RAIN
	float rainFactor = (input.WeatherData.y + 1.0) * 0.5;
	float4 rainStartPosition = -float4(EnvcubeVelocity.xyz, 0.0);
#			if defined(FO4CS_SUBSTRATE) && defined(EFFECTS11_MATERIALS)
	if (FO4SharedData::PresetDropEnabled)
		rainStartPosition.xyz *= FO4SharedData::PresetDropStretch;
#			endif
#		endif
	float3 weatherCell =
		(input.Position.xyz + EnvcubeParticleOffset_RotationOffset.xyz) / EnvcubeSize_row0.x;
	float3 weatherFraction = fmod(weatherCell, 1.0);
	float3 modelPosition =
		weatherFraction * EnvcubeSize_row0.x +
		(EnvcubeCameraOffset_Alpha.xyz - EnvcubeSize_row0.xxx * 0.5);
	float4 weatherPosition;
	weatherPosition.xyz = modelPosition;
	weatherPosition.w = 1.0;
#		ifdef ENVCUBE_RAIN
	float4 rainEnd = mul(WorldViewProj, weatherPosition);
	rainStartPosition += weatherPosition;
	float4 rainStart = mul(WorldViewProj, rainStartPosition);
	float4 projected = lerp(rainStart, rainEnd, rainFactor);
	projected.xy += input.WeatherData.xy;
#			ifdef FO4_REAL_RAIN
	output.RaindropData = 0.0;
	[branch] if (SharedData::realRainSettings.Enable)
	{
		output.RaindropData = FO4RealRain::PlaceDrop(input.Position.xyz, input.WeatherData.xy, EnvcubeParticleOffset_RotationOffset.xyz,
			EnvcubeCameraOffset_Alpha.xyz, EnvcubeCameraOffset_Alpha.w, EnvcubeSize_row0.x, WorldViewProj, EnvcubeVelocity.xyz * abs(input.WeatherData.y), modelPosition, projected);
		weatherPosition.xyz = modelPosition;
	}
#			endif
#		else
	float weatherSine;
	float weatherCosine;
	sincos(EnvcubeParticleOffset_RotationOffset.w, weatherSine, weatherCosine);
	float2 weatherRotation0 = float2(weatherCosine, -weatherSine);
	float2 weatherRotation1 = float2(weatherSine, weatherCosine);
	float2 weatherA = float2(
		dot(weatherRotation0, input.WeatherData.xy),
		dot(weatherRotation1, input.WeatherData.xy));
	float2 weatherB = float2(
		dot(weatherRotation0, input.WeatherData.zw),
		dot(weatherRotation1, input.WeatherData.zw));
	float2 snowOffset =
		weatherA * ScaleAdjust.xy + weatherB;
	float4 projected = mul(WorldViewProj, weatherPosition);
	projected.xy += snowOffset;
#		endif
#	else
#		ifdef SKINNED
	const float4 weights = float4(
		input.BlendWeight.xyz,
		1.0 - saturate(input.BlendWeight.x + input.BlendWeight.y +
					   input.BlendWeight.z));
	const int4 rows = (int4)(765.010010 * input.BlendIndices);
	const float3 origin = PosAdjust.xyz;
	const float3x4 boneTransform =
		weights.x * BoneMatrix(rows.x, origin) +
		weights.y * BoneMatrix(rows.y, origin) +
		weights.z * BoneMatrix(rows.z, origin) +
		weights.w * BoneMatrix(rows.w, origin);
	const float3 skinnedPosition =
		TransformPoint(boneTransform, float4(input.Position.xyz, 1.0));
	const float4 position = float4(skinnedPosition, 1.0);
	float4 projected = float4(
		dot(WorldToClip[0], position),
		dot(WorldToClip[1], position),
		dot(WorldToClip[2], position),
		dot(WorldToClip[3], position));
#		elif defined(COMPOSED_VERTEX_INPUT)
	float4 projected = mul(WorldViewProj, input.Position);
#		else
	float4 projected = mul(WorldViewProj, float4(input.Position.xyz, 1.0));
#		endif
#	endif
#	ifdef SKY_OBJECT
	projected.z = projected.w;
#	endif
	output.Position = projected;
#	ifdef MEMBRANE
#		ifdef PROJECTED_UV
	float projectedU = atan2(input.Position.x, input.Position.y);
	projectedU /= 3.1416;
	output.TexCoord.x =
		abs(projectedU) * EyePosition_row2.w + EyePosition_row2.y;
	output.TexCoord.y =
		input.Position.z * EyePosition_row2.z + EyePosition_row2.x;
#		else
	output.TexCoord.xy =
		input.TexCoord * EyePosition_row2.zw + EyePosition_row2.xy;
#		endif
#		if defined(ALPHA_TEST) || (defined(SKINNED) && !defined(NORMALS))
	output.TexCoord.z = input.TexCoord.x;
#		else
	output.TexCoord.z = 1.0;
#		endif
	output.TexCoord.w = input.TexCoord.y;
#	elif defined(TEXTURE)
#		ifdef INDEXED_TEXTURE
	uint indexedTexture = (uint)input.Position.w;
	float2 baseTexCoord =
		IndexedTextureTransforms[indexedTexture].yw * input.TexCoord +
		IndexedTextureTransforms[indexedTexture].xz;
#		else
	float2 baseTexCoord = input.TexCoord;
#		endif
	output.TexCoord.xy =
		baseTexCoord * PerMaterial[0].zw + PerMaterial[0].xy;
#		ifdef PARTICLE_DISTORTION
	output.TexCoord.z = baseTexCoord.x;
#		else
	output.TexCoord.z = 1.0;
#		endif
	output.TexCoord.w = baseTexCoord.y;
#	else
	output.TexCoord = float4(0.0, 0.0, 1.0, 0.0);
#	endif
#	ifdef PIPBOY_SCREEN
#		ifndef ENVMAP
	output.EyeVector = float4(normalize(-input.Position.xyz), 0.0);
#		endif
#	endif
#	ifdef MEMBRANE
#		if defined(SKINNED) && defined(NORMALS)
	output.EyeVector = float4(normalize(-skinnedPosition), 1.0);
#		else
	output.EyeVector =
		float4(normalize(EyePosition_row0.xyz - input.Position.xyz), 1.0);
#		endif
#	endif
#	ifdef VC
	output.Color = input.Color;
#	endif
#	if (defined(FALLOFF) || defined(RGB_FALLOFF)) && !defined(WEATHER)
#		ifdef SKINNED
	float3 modelViewPosition = skinnedPosition;
#		else
	float3 modelViewPosition =
		mul(World, float4(input.Position.xyz, 1.0));
#		endif
	float3 viewDirection = normalize(-modelViewPosition);
#		if defined(ENVMAP) && !defined(PIPBOY_SCREEN)
	output.EyeVector.xyz = viewDirection;
#		endif
#		ifdef MERGE_INSTANCED
	float3 localNormal = mergedNormal;
#		else
	float3 localNormal = input.Normal.xyz * 2.0 - 1.0;
#		endif
#		ifdef MERGE_INSTANCED
	localNormal = mul(localNormal, instanceBasis);
#		endif
#		ifdef SKINNED
	float3 modelViewNormal = TransformAxis(boneTransform, localNormal);
#		else
	float3 modelViewNormal;
	modelViewNormal.x = dot(World[0].xyz, localNormal);
	modelViewNormal.y = dot(World[1].xyz, localNormal);
	modelViewNormal.z = dot(World[2].xyz, localNormal);
	modelViewNormal = normalize(modelViewNormal);
#		endif
	float falloff = saturate(
		(abs(dot(modelViewNormal, viewDirection)) - PerMaterial[2].x) /
		(PerMaterial[2].y - PerMaterial[2].x));
	falloff = falloff * falloff * (3.0 - 2.0 * falloff);
	output.TexCoord.z =
		lerp(PerMaterial[2].z, PerMaterial[2].w, falloff);
#	endif
#	if (defined(FALLOFF) || defined(RGB_FALLOFF)) && defined(WEATHER)
	float3 modelViewNormal = normalize(float3(
		World[0].z,
		World[1].z,
		World[2].z));
	float3 modelViewPosition = mul(World, weatherPosition);
	float3 viewDirection = normalize(-modelViewPosition);
	float falloff = saturate(
		(abs(dot(modelViewNormal, viewDirection)) - PerMaterial[2].x) /
		(PerMaterial[2].y - PerMaterial[2].x));
	falloff = falloff * falloff * (3.0 - 2.0 * falloff);
	output.TexCoord.z =
		lerp(PerMaterial[2].z, PerMaterial[2].w, falloff);
#	endif
#	ifdef WEATHER
	output.WeatherCoord.x = dot(OcclusionWorldViewProj[0], weatherPosition);
	output.WeatherCoord.y = -dot(OcclusionWorldViewProj[1], weatherPosition);
	output.WeatherCoord.z = dot(OcclusionWorldViewProj[2], weatherPosition);
	output.WeatherCoord.w = dot(OcclusionWorldViewProj[3], weatherPosition);
#	endif
#	ifdef ENVMAP
#		ifdef WEATHER
	float3 eyeVector = EyePosition.xyz - input.Position.xyz;
	output.EyeVector.x = dot(World[0].xyz, eyeVector);
	output.EyeVector.y = dot(World[1].xyz, eyeVector);
	output.EyeVector.z = dot(World[2].xyz, eyeVector);
	output.EyeVector.w = 0.0;
	output.Tangent = float3(
		World[0].x,
		World[1].x,
		World[2].x);
	output.Bitangent = float3(
		World[0].y,
		World[1].y,
		World[2].y);
	output.Normal = float3(
		World[0].z,
		World[1].z,
		World[2].z);
#		else
#			ifdef PIPBOY_SCREEN
	output.EyeVector =
		float4(normalize(EyePosition_row0.xyz - input.Position.xyz), 0.0);
	float3 outputNormal = modelViewNormal;
#			elif !defined(FALLOFF) && !defined(RGB_FALLOFF)
#				ifdef MERGE_INSTANCED
	float3 eyeVector = EyePosition.xyz - vertexPosition.xyz;
#				elif defined(SKINNED)
	float3 eyeVector = -skinnedPosition;
#				else
	float3 eyeVector = EyePosition.xyz - input.Position.xyz;
#				endif
#				ifdef SKINNED
	output.EyeVector = float4(normalize(eyeVector), 0.0);
#				else
	output.EyeVector.x = dot(World[0].xyz, eyeVector);
	output.EyeVector.y = dot(World[1].xyz, eyeVector);
	output.EyeVector.z = dot(World[2].xyz, eyeVector);
#				endif
#				ifdef MERGE_INSTANCED
	float3 outputNormal = mul(mergedNormal, instanceBasis);
#				else
	float3 outputNormal = input.Normal.xyz * 2.0 - 1.0;
#				endif
#				ifdef SKINNED
	outputNormal = TransformAxis(boneTransform, outputNormal);
#				endif
#			elif defined(SHADER_FIXES) && !defined(SKINNED)
	// World rotates the normal below; stock passes it already rotated.
	float3 outputNormal = localNormal;
#			else
	float3 outputNormal = modelViewNormal;
#			endif
	output.EyeVector.w = 0.0;
#			ifdef MERGE_INSTANCED
	float3 tangent = float3(
		input.Position.w,
		mergedNormalW,
		mergedBinormalW);
#			else
	float3 tangent = float3(
		input.Position.w,
		input.Normal.w * 2.0 - 1.0,
		input.Binormal.w * 2.0 - 1.0);
#			endif
#			ifdef MERGE_INSTANCED
	tangent = mul(tangent, instanceBasis);
#			elif defined(SKINNED)
	tangent = TransformAxis(boneTransform, tangent);
#			endif
	output.Tangent.x = dot(tangent, World[0].xyz);
	output.Tangent.y = dot(tangent, World[1].xyz);
	output.Tangent.z = dot(tangent, World[2].xyz);
#			ifdef MERGE_INSTANCED
	float3 localBitangent = mergedBinormal;
#			else
	float3 localBitangent = input.Binormal.xyz * 2.0 - 1.0;
#			endif
#			ifdef MERGE_INSTANCED
	localBitangent = mul(localBitangent, instanceBasis);
#			elif defined(SKINNED)
	localBitangent = TransformAxis(boneTransform, localBitangent);
#			endif
	output.Bitangent.x = dot(localBitangent, World[0].xyz);
	output.Bitangent.y = dot(localBitangent, World[1].xyz);
	output.Bitangent.z = dot(localBitangent, World[2].xyz);
	output.Normal.x = dot(outputNormal, World[0].xyz);
	output.Normal.y = dot(outputNormal, World[1].xyz);
	output.Normal.z = dot(outputNormal, World[2].xyz);
#			ifdef PIPBOY_SCREEN
	output.EffectNormal = modelViewNormal;
#			endif
#		endif
#	endif
	float3 viewPosition;
	viewPosition.x = dot(ClipToView[0], projected);
	viewPosition.y = dot(ClipToView[1], projected);
	viewPosition.z = dot(ClipToView[2], projected);
#	ifdef SOFT
	output.ParticlePosition.z = projected.w / PerMaterial[1].x;
#	endif
	float fogPlane = dot(ViewToWorld[2], float4(viewPosition, 1.0));
	fogPlane += PosAdjust.z;
	float distanceRamp =
		length(viewPosition) * FogDistanceAndLowHeightRamps.x - FogDistanceAndLowHeightRamps.z;
	float distanceFactor = saturate(distanceRamp);
	float2 fogRamp =
		saturate(fogPlane.xx * FogHeightRamps.xy - FogHeightRamps.zw);
	float fogAmount = lerp(fogRamp.x, fogRamp.y, distanceFactor);
	float fogDensity =
		(1.0 - fogAmount) + fogAmount * FogColor2.w;
	float fogLimit = FogColor1.w;
	if (distanceRamp > 0.75) {
		fogLimit = min(
			lerp(
				FogColor1.w,
				1.0,
				(distanceFactor - 0.75) * 4.0),
			1.0);
	}
	float nearScale =
		distanceRamp < 0.015 ? distanceFactor * 66.666672 : 1.0;
	float fogCurve = min(pow(distanceFactor, FogColor0.w), fogLimit);
	float3 nearFog = lerp(FogColor0.xyz, FogColor2.xyz, fogCurve);
	float3 farFog = lerp(FogColor1.xyz, FogColor3.xyz, fogCurve);
	output.FogParam.xyz = lerp(nearFog, farFog, fogAmount);
	output.FogParam.w = (fogCurve * fogDensity) * nearScale;
#	ifdef PIPBOY_SCREEN
#		ifndef ENVMAP
	output.EffectNormal = float3(0.0, 0.0, 1.0);
#		endif
#	endif
#	if defined(MEMBRANE) && defined(NORMALS)
#		ifdef SKINNED
	output.EffectNormal = TransformAxis(
		boneTransform, input.Normal.xyz * 2.0 - 1.0);
#		else
	output.EffectNormal = input.Normal.xyz * 2.0 - 1.0;
#		endif
#	endif
#	if defined(SKINNED) && defined(MEMBRANE) && !defined(NORMALS)
	output.MembraneTangentX = float3(1.0, 0.0, 0.0);
	output.MembraneTangentY = float3(0.0, 1.0, 0.0);
	output.MembraneTangentZ = float3(0.0, 0.0, 1.0);
#	endif
#	ifdef LIGHTING
#		ifdef WEATHER
	output.MSPosition = modelPosition;
#		elif defined(SKINNED)
	output.MSPosition = skinnedPosition;
#		else
	output.MSPosition = input.Position.xyz;
#		endif
#	endif
#	if defined(PARTICLES) && defined(SOFT)
	output.ParticlePosition.x = 0.0;
	output.ParticlePosition.y = input.ParticleData;
#	elif defined(PARTICLES)
	output.ParticlePosition.xz = 0.0;
	output.ParticlePosition.y = input.ParticleData;
#	elif defined(SOFT)
	output.ParticlePosition.xy = 0.0;
#	endif
	return output;
}
#endif
