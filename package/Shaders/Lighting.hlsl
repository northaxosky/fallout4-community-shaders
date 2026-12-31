// FO4: only while a record draws does the host set FO4_TRUE_PBR_DRAW.
#if defined(FO4_TRUE_PBR) && (!defined(BSLIGHTING_PS_SOURCE) || defined(FO4_TRUE_PBR_DRAW)) && !(defined(MENU_SCREEN) || defined(FACE) || defined(SKIN_TINT) || defined(HAIR))
#	define FO4_TRUE_PBR_BRANCH
#endif

#if defined(BSLIGHTING_PS_SOURCE)
// SPDX-License-Identifier: GPL-3.0-or-later
// AE 1.11.240, shaders011.fxp ordinals 1498-1515.
// Statement and operand order match the native bytecode; keep them.

#	ifdef MENU_SCREEN
cbuffer PerFrame : register(b0)
{
	float4 frameData[1];
};
#	endif

// [1] tint or LUT scale; [2].x envmap scale; [7].x subsurface, .y backlight.
cbuffer PerMaterial : register(b1)
{
	float4 materialData[8];
};

// [0-1] light; [2].z alpha; [3] test, emission; [10].x shadow; [11].xy scales.
cbuffer PerGeometry : register(b2)
{
	float4 geometryData[13];
	// Split so FXC indexes cb2[r + 13] and cb2[r + 19], as the native blobs do.
	float4 PointLightPosition[6];  // xyz position, w radius
	float4 PointLightColor[6];     // xyz color; [0].w light count
	float4 DirShadowMapProj[12];   // 4 cascades x 3 rows
	float4 SplitDistances;         // xyz cascade splits, w shadow far
};

SamplerState diffuseSampler : register(s0);
SamplerState normalSampler : register(s1);
SamplerState smoothnessSampler : register(s2);
#	ifdef ENVMAP
SamplerState environmentSampler : register(s4);
#	endif
#	ifdef GLOWMAP
SamplerState glowSampler : register(s6);
#	endif
#	ifdef MENU_SCREEN
SamplerState overlaySampler : register(s12);
#	endif
#	ifdef GRADIENT_REMAP
SamplerState baseLookupSampler : register(s15);
#	endif
SamplerState shadowSampler : register(s14);

Texture2D<float4> diffuseTexture : register(t0);
Texture2D<float4> normalTexture : register(t1);
Texture2D<float4> smoothnessTexture : register(t2);  // x specular, y gloss
#	ifdef ENVMAP
TextureCube<float4> environmentTexture : register(t4);
#	endif
#	ifdef GLOWMAP
Texture2D<float4> glowTexture : register(t6);
#	endif
#	ifdef MENU_SCREEN
Texture2D<float4> overlayTexture : register(t12);
#	endif
#	ifdef GRADIENT_REMAP
Texture2D<float4> baseLookupTexture : register(t15);  // u from diffuse.y
#	endif
Texture2DArray<float4> shadowTexture : register(t14);

struct PSInput
{
	float4 position: SV_POSITION0;
	float2 texCoord: TEXCOORD0;
	float4 worldPosition: TEXCOORD4;  // xyz model position, w projected depth
#	ifndef MODELSPACENORMALS
	float3 tangentX: TEXCOORD1;
	float3 tangentY: TEXCOORD2;
	float3 tangentZ: TEXCOORD3;
#	endif
	float3 eyeDirection: TEXCOORD5;
	float4 color: COLOR0;
#	if defined(FO4_TRUE_PBR_BRANCH)
	float3 encodedColor: COLOR1;
#	endif
	bool isFrontFace: SV_IsFrontFace;
};

#	if defined(FO4_TRUE_PBR_BRANCH)
#		include "FO4/TruePBR/Forward.hlsli"
#	endif

struct PSOutput
{
	float4 color: SV_Target0;
};

float GetOrenNayar(
	float NdotL,
	float NdotV,
	float cosPhi,
	float sinView,
	float A,
	float B)
{
	float s = sqrt(saturate(sinView * (1.0 - NdotL * NdotL)));
	s = s / max(NdotV, NdotL);
	float lambert = max(NdotL, 0.0);
	return lambert * (B * max(cosPhi, 0.0) * s + A);
}

// FLT_EPSILON stays spelled out: a literal 0.0 folds the max away.
float GetSpecularDirectional(
	float3 viewDirection,
	float3 lightDirection,
	float3 normal,
	float NdotLSat,
	float NdotVSat,
	float specularPower,
	float specularScale)
{
	float3 halfway = normalize(viewDirection + lightDirection);
	float VdotH = saturate(dot(viewDirection, halfway));
	float NdotH = saturate(dot(halfway, normal));

	float normalization = (specularPower + 2.0) * 0.15915494;
	float distribution = normalization * pow(NdotH, specularPower);

	float denom = max(VdotH, 1.1920929e-07);
	float smaller = min(NdotLSat, NdotVSat);
	float twiceNdotH = NdotH + NdotH;
	float geometry;
	if (denom >= smaller * twiceNdotH) {
		float ratio = (NdotVSat == smaller) ? 1.0 : NdotLSat / NdotVSat;
		geometry = (twiceNdotH * ratio) / denom;
	} else {
		geometry = 1.0 / NdotVSat;
	}

	float f = 1.0 - VdotH;
	float fresnel = min(lerp(pow(f, 5), 1.0, 0.2), 1.0);

	return specularScale * min(fresnel * geometry * distribution * 0.25, 15.0);
}

// The native copies differ in operand order; one helper cannot emit both.
float GetSpecularPoint(
	float3 viewDirection,
	float3 lightDirection,
	float3 normal,
	float NdotLSat,
	float NdotVSat,
	float specularPower,
	float specularScale)
{
	float3 halfway = normalize(viewDirection + lightDirection);
	float VdotH = saturate(dot(viewDirection, halfway));
	float NdotH = saturate(dot(halfway, normal));

	float normalization = (specularPower + 2.0) * 0.15915494;
	float distribution = normalization * pow(NdotH, specularPower);

	float denom = max(VdotH, 1.1920929e-07);
	float smaller = min(NdotVSat, NdotLSat);
	float twiceNdotH = NdotH + NdotH;
	float geometry;
	if (denom >= smaller * twiceNdotH) {
		float ratio = (NdotVSat == smaller) ? 1.0 : NdotLSat / NdotVSat;
		geometry = (twiceNdotH * ratio) / denom;
	} else {
		geometry = 1.0 / NdotVSat;
	}

	float f = 1.0 - VdotH;
	float fresnel = min(lerp(pow(f, 5), 1.0, 0.2), 1.0);

	return specularScale * min(fresnel * geometry * distribution * 0.25, 15.0);
}

PSOutput main(PSInput input)
{
	float3 viewDirection = normalize(input.eyeDirection);

	float2 uv = input.texCoord;
#	if defined(FO4_TRUE_PBR_BRANCH)
#		ifdef GRADIENT_REMAP
	// The palette takes red as a row offset.
	input.encodedColor = 1.0;
#		endif
	const TruePBRForward::Draw pbrDraw = TruePBRForward::Begin(input, viewDirection);
	uv = pbrDraw.uv;
#	endif

	float4 baseColor = diffuseTexture.Sample(diffuseSampler, uv);
#	if defined(FO4_TRUE_PBR_BRANCH)
	// Lighting.hlsl:2085: the test reads the undisplaced UV.
	[branch] if (pbrDraw.marches)
		baseColor.w = diffuseTexture.Sample(diffuseSampler, input.texCoord).w;
#	endif

#	ifdef MODELSPACENORMALS
	float3 rawNormal =
		normalTexture.Sample(normalSampler, uv).xyz * 2.0 - 1.0;
#	else
	float2 rawNormalXY =
		normalTexture.Sample(normalSampler, uv).xy * 2.0 - 1.0;
	float3 rawNormal =
		float3(rawNormalXY, sqrt(1.0 - min(dot(rawNormalXY, rawNormalXY), 1.0)));
#	endif

#	ifdef GRADIENT_REMAP
	// The vertex pow comes first; swapping the two diverges.
	float vertexGamma = pow(input.color.x, 0.45454547);
	float lookupU = pow(baseColor.y, 0.45454547);
	float lookupV = materialData[1].x - (1.0 - vertexGamma);
	float3 baseTint = baseLookupTexture.SampleLevel(
										   baseLookupSampler, float2(lookupU, lookupV), 0.0)
	                      .xyz;
#	endif

	float4 materialSample = smoothnessTexture.Sample(smoothnessSampler, uv);
	float2 material = materialSample.xy;
	float glossiness = material.y * geometryData[11].x;
	float specularMask = material.x * geometryData[11].y;
	float translucency =
		3.0 - 3.0 / (exp2(((1.0 - material.y * geometryData[11].x) * 2.0 - 1.0) * 8.65591) + 1.0);
	// Power before scale, or FXC sinks the pi multiply into the specular tail.
	float specularPower = exp2(glossiness * 10.0 + 1.0);
	float specularScale = specularMask * 3.1415927;

#	if defined(FACE) || defined(SKIN_TINT)
	// Kept unsimplified: base*base + 2*t*(1 - base), never 2*base - base*base.
#		ifdef SKIN_TINT
	float3 blendTerm = baseColor.xyz * materialData[1].xyz;
#		else
	float3 blendTerm = baseColor.xyz;
#		endif
	blendTerm = blendTerm + blendTerm;
	blendTerm = blendTerm - blendTerm * baseColor.xyz;
	baseColor.xyz = baseColor.xyz * baseColor.xyz + blendTerm;
#	endif

#	ifdef MODELSPACENORMALS
	// Model-space maps store (x, z, y); the front-face flip is on logical y.
	float flipped = input.isFrontFace ? rawNormal.z : -rawNormal.z;
	float3 normal = float3(rawNormal.x, flipped, rawNormal.y);
#	else
	float3 tbnNormal = normalize(
		mul(float3x3(input.tangentX, input.tangentY, input.tangentZ), rawNormal));
	float flipped = input.isFrontFace ? tbnNormal.y : -tbnNormal.y;
	float3 normal = float3(tbnNormal.x, flipped, tbnNormal.z);
#	endif

#	ifndef GRADIENT_REMAP
	float3 baseTint = baseColor.xyz;
#	endif

	// Explicit else-assignments (not early return) keep the native if/else blocks.
	float shadow;
	if (geometryData[10].x == 1.0) {
		if (input.worldPosition.w < SplitDistances.w) {
			float4 row0 = DirShadowMapProj[0];
			float4 row1 = DirShadowMapProj[1];
			float4 row2 = DirShadowMapProj[2];
			float cascade = 0.0;
			// Declared z,y,x so the packed compare lands as cb2[37].zyxz.
			bool cascade2 = SplitDistances.z < input.worldPosition.w;
			bool cascade1 = SplitDistances.y < input.worldPosition.w;
			bool cascade0 = SplitDistances.x < input.worldPosition.w;
			if (cascade0) {
				row0 = DirShadowMapProj[3];
				row1 = DirShadowMapProj[4];
				row2 = DirShadowMapProj[5];
				cascade = 1.0;
			}
			if (cascade1) {
				row0 = DirShadowMapProj[6];
				row1 = DirShadowMapProj[7];
				row2 = DirShadowMapProj[8];
				cascade = 2.0;
			}
			if (cascade2) {
				row0 = DirShadowMapProj[9];
				row1 = DirShadowMapProj[10];
				row2 = DirShadowMapProj[11];
				cascade = 3.0;
			}
			float4 shadowPosition = float4(input.worldPosition.xyz, 1.0);
			float shadowU = dot(row0, shadowPosition);
			float shadowV = dot(row1, shadowPosition);
			float shadowZ = dot(row2, shadowPosition);
			shadow = shadowTexture.Sample(
									  shadowSampler,
									  float3(shadowU, shadowV, cascade))
			                     .x >= shadowZ ?
			             1.0 :
			             0.0;
		} else {
			shadow = 1.0;
		}
	} else {
		shadow = 1.0;
	}

	PSOutput psout;
#	if defined(FO4_TRUE_PBR_BRANCH)
	[branch] if (pbrDraw.active)
		psout.color.xyz = TruePBRForward::Shade(pbrDraw, input, viewDirection, baseTint, materialSample, rawNormal, shadow);
	else
#	endif
	{
		float roughness = -geometryData[11].x + 1.0;
		float NdotV = dot(viewDirection, normal);
		float NdotL = dot(geometryData[0].xyz, normal);
		float3 viewTangent = viewDirection - normal * NdotV;
		float3 lightTangent = geometryData[0].xyz - normal * NdotL;
		float cosPhi = dot(viewTangent, lightTangent);

		float roughness2 = roughness * roughness;
		float A = 1.0 - (roughness2 / (roughness2 + 0.57)) * 0.5;
		float B = (roughness2 / (roughness2 + 0.09)) * 0.45;

		float sinView = 1.0 - NdotV * NdotV;
		float3 lightsDiffuse =
			GetOrenNayar(NdotL, NdotV, cosPhi, sinView, A, B) * geometryData[1].xyz;

		float NdotLSat = min(max(NdotL, 0.0), 1.0);
		float NdotVSat = saturate(NdotV);
		float rimBase = pow(1.0 - NdotVSat, 0.01);

		float backscatter =
			NdotLSat * (rimBase * saturate(dot(viewDirection, -geometryData[0].xyz)));
		lightsDiffuse = lightsDiffuse * shadow + translucency * (backscatter * geometryData[1].xyz);

#	ifdef ENVMAP
		// This form preserves the native commutative-mul operand order.
		float3 rimColor = lerp(
			0.0.xxx,
			baseTint * materialData[7].y,
			saturate(-NdotL));
#	else
		float3 rimColor = baseTint * materialData[7].y * saturate(-NdotL);
#	endif
		lightsDiffuse = geometryData[1].xyz * rimColor + lightsDiffuse;

		float softLight =
			max(saturate((NdotL + materialData[7].x) / (materialData[7].x + 1.0)) - NdotLSat, 0.0);
		lightsDiffuse = (softLight * geometryData[1].xyz) * baseTint + lightsDiffuse;
		// Native applies the shadow a second time over the whole accumulation.
		lightsDiffuse = shadow * lightsDiffuse;

		float specular = GetSpecularDirectional(
			viewDirection, geometryData[0].xyz, normal,
			NdotLSat, NdotVSat, specularPower, specularScale);
		float3 lightsSpecular = shadow * (NdotLSat * (specular * geometryData[1].xyz));

		// Native uses x - frac(x), and the guard splits the accumulators.
		float lightCount =
			max(min(PointLightColor[0].w - frac(PointLightColor[0].w), 20.0), 0.0);
		if (0.0 < lightCount) {
			for (int lightIndex = 0; lightIndex < lightCount; lightIndex++) {
				float3 lightVector =
					PointLightPosition[lightIndex].xyz - input.worldPosition.xyz;
				float lightLengthSq = dot(lightVector, lightVector);
				float attenuation =
					saturate(sqrt(lightLengthSq) / PointLightPosition[lightIndex].w);
				attenuation = pow(1.0 - attenuation * attenuation, 2.2);
				float3 lightDirection = lightVector * rsqrt(lightLengthSq);

				float pointNdotL = dot(lightDirection, normal);
				float3 pointTangent = lightDirection - normal * pointNdotL;
				float pointCosPhi = dot(viewTangent, pointTangent);
				float pointDiffuse =
					GetOrenNayar(pointNdotL, NdotV, pointCosPhi, sinView, A, B);

				float3 pointDiffuseColor = pointDiffuse * PointLightColor[lightIndex].xyz;
				float attenuationSq = attenuation * attenuation;
				lightsDiffuse = attenuationSq * pointDiffuseColor + lightsDiffuse;

				float pointNdotLSat = min(max(pointNdotL, 0.0), 1.0);
				float pointBack =
					pointNdotLSat * (rimBase * saturate(dot(viewDirection, -lightDirection)));
				lightsDiffuse = (translucency * (pointBack * PointLightColor[lightIndex].xyz)) *
				                    attenuation +
				                lightsDiffuse;

				float pointSpecular = GetSpecularPoint(
					viewDirection, lightDirection, normal,
					pointNdotLSat, NdotVSat, specularPower, specularScale);
				// Native overwrites the specular of every earlier light.
				lightsSpecular = attenuation *
				                 (pointNdotLSat * (pointSpecular * PointLightColor[lightIndex].xyz));
			}
		}

#	ifdef GLOWMAP
		float3 emitColor =
			geometryData[3].yzw * glowTexture.Sample(glowSampler, uv).xyz;
#	else
		float3 emitColor = geometryData[3].yzw;
#	endif

#	ifdef ENVMAP
		// The gloss term is 1/rsqrt(x), not sqrt(x).
		float envLod = input.position.z * 0.001953125 + (1.0 - material.y) * 6.0;
		float envMask = material.x * 3.0;
		float envStrength =
			envMask * min(1.0 / rsqrt(saturate(material.y - 0.3)), 1.0) * geometryData[11].y;
		float3 envReflect = -(2.0 * NdotV * normal - viewDirection);
		float3 envColor = environmentTexture.SampleLevel(
												environmentSampler, envReflect, envLod)
		                      .xyz *
		                  envStrength * materialData[2].x;
#	endif

		float3 accumulated = lightsDiffuse + emitColor;

#	if defined(HAIR)
		// Inlined, not hoisted: native schedules the lerp after the base multiply.
		psout.color.xyz = accumulated * baseTint *
		                      lerp(1.0.xxx, materialData[1].xyz, input.color.y) +
		                  lightsSpecular;
#	elif defined(GRADIENT_REMAP)
		psout.color.xyz = accumulated * baseTint + lightsSpecular;
#	else
		psout.color.xyz = accumulated * baseTint * input.color.xyz + lightsSpecular;
#	endif

#	ifdef ENVMAP
		psout.color.xyz = envColor * accumulated + psout.color.xyz;
#	endif
	}

	// clip, since FXC hoists an if/discard above the color write.
#	ifdef TREE_ANIM
	clip(baseColor.w - geometryData[3].x);
#	else
	clip(baseColor.w * input.color.w - geometryData[3].x);
#	endif

#	ifdef MENU_SCREEN
	float4 overlay = overlayTexture.Sample(overlaySampler, uv);
	// The operand order is load-bearing; overlay.w first diverges.
	float3 overlayColor = pow(overlay.xyz, 2.2) * overlay.w;
	float overlayBlend = 1.0 - overlay.w * frameData[0].x;
	psout.color.xyz = psout.color.xyz * overlayBlend + overlayColor;
#	endif

	psout.color.w = geometryData[2].z;
	return psout;
}
#elif defined(BSLIGHTING_VS_SOURCE)
// SPDX-License-Identifier: GPL-3.0-or-later
// AE 1.11.240, shaders011.fxp ordinals 1480-1497.
// Statement and operand order match the native bytecode; keep them.

#	ifdef SKINNED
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
};
#	endif

// [2].xy texcoord offset, .zw scale.
cbuffer PerMaterial : register(b1)
{
	float4 materialData[3];
};

// [0-3] WVP, [4-6] world, [7].xyz eye, or [3].xyz skinned; [12] tree animation.
cbuffer PerGeometry : register(b2)
{
	float4 geometryData[13];
};

#	ifdef SKINNED
cbuffer PerSkin : register(b10)
{
	float4 boneData[180];
};
#	endif

struct VSInput
{
	float4 position: POSITION0;
	float2 texCoord: TEXCOORD0;
#	ifndef MODELSPACENORMALS
	float4 normal: NORMAL0;
	float4 binormal: BINORMAL0;
#		ifdef VC
	float4 color: COLOR0;
#		endif
#	endif
#	ifdef SKINNED
	float4 blendWeight: BLENDWEIGHT0;
	float4 blendIndices: BLENDINDICES0;
#	endif
};

struct VSOutput
{
	float4 position: SV_POSITION0;
	float2 texCoord: TEXCOORD0;
	float4 worldPosition: TEXCOORD4;
#	ifndef MODELSPACENORMALS
	float3 tangentX: TEXCOORD1;
	float3 tangentY: TEXCOORD2;
	float3 tangentZ: TEXCOORD3;
#	endif
	float3 eyeDirection: TEXCOORD5;
	float4 color: COLOR0;
#	if defined(FO4_TRUE_PBR_BRANCH)
	// FO4: stock interpolates decoded vertex color; upstream decodes per pixel.
	float3 encodedColor: COLOR1;
#	endif
};

#	ifdef SKINNED
float3x4 boneMatrix(int row, float3 origin)
{
	return float3x4(
		boneData[row] - float4(0.0, 0.0, 0.0, origin.x),
		boneData[row + 1] - float4(0.0, 0.0, 0.0, origin.y),
		boneData[row + 2] - float4(0.0, 0.0, 0.0, origin.z));
}

float3 transformPoint(float3x4 transform, float4 value)
{
	return float3(
		dot(value, transform[0]),
		dot(value, transform[1]),
		dot(value, transform[2]));
}

float3 transformAxis(float3x4 transform, float3 axis)
{
	return normalize(float3(
		dot(axis, transform[0].xyz),
		dot(axis, transform[1].xyz),
		dot(axis, transform[2].xyz)));
}
#	elif defined(ENVMAP)
float3 transformAxis(float3 axis)
{
	return float3(
		dot(axis, geometryData[4].xyz),
		dot(axis, geometryData[5].xyz),
		dot(axis, geometryData[6].xyz));
}
#	endif

VSOutput main(VSInput input)
{
	VSOutput output;

#	ifdef SKINNED
	const float4 weights = float4(
		input.blendWeight.xyz,
		1.0 - saturate(input.blendWeight.x + input.blendWeight.y +
					   input.blendWeight.z));
	const int4 rows = (int4)(765.010010 * input.blendIndices);
	const float3 origin = PosAdjust.xyz;
	const float3x4 boneTransform =
		weights.x * boneMatrix(rows.x, origin) +
		weights.y * boneMatrix(rows.y, origin) +
		weights.z * boneMatrix(rows.z, origin) +
		weights.w * boneMatrix(rows.w, origin);
	const float3 modelPosition =
		transformPoint(boneTransform, float4(input.position.xyz, 1.0));
#	elif defined(TREE_ANIM)
	const float phase = geometryData[12].w * geometryData[12].y * geometryData[12].x;
	const float offset = dot(input.position.xyz, 1.0);
	float2 wave =
		frac(phase * float2(0.1, 0.25) + offset + 0.5) * 2.0 - 1.0;
	wave = abs(wave);
	wave = wave * wave * (3.0 - 2.0 * wave);
	const float displacement =
		(wave.x + wave.y * 0.1) * (input.color.a * geometryData[12].z);
	const float3 modelPosition =
		input.position.xyz + (input.normal.xyz * 2.0 - 1.0) * displacement;
#	else
	const float3 modelPosition = input.position.xyz;
#	endif

	const float4 position = float4(modelPosition, 1.0);
#	ifdef SKINNED
	const float depth = dot(WorldToClip[2], position);
	output.position = float4(
		dot(WorldToClip[0], position),
		dot(WorldToClip[1], position),
		depth,
		dot(WorldToClip[3], position));
#	else
	const float depth = dot(geometryData[2], position);
	output.position = float4(
		dot(geometryData[0], position),
		dot(geometryData[1], position),
		depth,
		dot(geometryData[3], position));
#	endif
	output.texCoord =
		input.texCoord * materialData[2].zw + materialData[2].xy;

#	if defined(ENVMAP) && !defined(SKINNED)
	const float3 worldPosition = float3(
		dot(geometryData[4], position),
		dot(geometryData[5], position),
		dot(geometryData[6], position));
#	else
	const float3 worldPosition = modelPosition;
#	endif
	output.worldPosition = float4(worldPosition, depth);
#	ifdef SKINNED
	output.eyeDirection = geometryData[3].xyz - worldPosition;
#	else
	output.eyeDirection = geometryData[7].xyz - worldPosition;
#	endif

#	if defined(SKINNED) || defined(ENVMAP)
	const float3 axisX = float3(
		input.position.w,
		input.normal.w * 2.0 - 1.0,
		input.binormal.w * 2.0 - 1.0);
	const float3 axisY = input.binormal.xyz * 2.0 - 1.0;
	const float3 axisZ = input.normal.xyz * 2.0 - 1.0;
#		ifdef SKINNED
	const float3 worldAxisX = transformAxis(boneTransform, axisX);
	const float3 worldAxisY = transformAxis(boneTransform, axisY);
	const float3 worldAxisZ = transformAxis(boneTransform, axisZ);
#		else
	const float3 worldAxisX = transformAxis(axisX);
	const float3 worldAxisY = transformAxis(axisY);
	const float3 worldAxisZ = transformAxis(axisZ);
#		endif
	output.tangentX = float3(worldAxisX.x, worldAxisY.x, worldAxisZ.x);
	output.tangentY = float3(worldAxisX.y, worldAxisY.y, worldAxisZ.y);
	output.tangentZ = float3(worldAxisX.z, worldAxisY.z, worldAxisZ.z);
#	elif !defined(MODELSPACENORMALS)
	output.tangentX = float3(
		input.position.w,
		input.binormal.x * 2.0 - 1.0,
		input.normal.x * 2.0 - 1.0);
	output.tangentY.xz = input.normal.wy * 2.0 - 1.0;
	output.tangentY.y = input.binormal.y * 2.0 - 1.0;
	output.tangentZ = float3(
		input.binormal.w * 2.0 - 1.0,
		input.binormal.z * 2.0 - 1.0,
		input.normal.z * 2.0 - 1.0);
#	endif

#	if defined(VC) && !defined(MODELSPACENORMALS)
	output.color = float4(pow(input.color.rgb, 2.2), input.color.a);
#		if defined(FO4_TRUE_PBR_BRANCH)
	output.encodedColor = input.color.rgb;
#		endif
#	else
	output.color = 1.0;
#		if defined(FO4_TRUE_PBR_BRANCH)
	output.encodedColor = 1.0;
#		endif
#	endif
	return output;
}
#endif
