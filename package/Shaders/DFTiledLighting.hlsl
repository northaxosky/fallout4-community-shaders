#ifndef DFTILEDLIGHTING_VARIANT
#	error "DFTILEDLIGHTING_VARIANT must be 0, 1, 2, or 3"
#endif

#if DFTILEDLIGHTING_VARIANT < 0 || DFTILEDLIGHTING_VARIANT > 3
#	error "DFTILEDLIGHTING_VARIANT must be 0, 1, 2, or 3"
#endif

#if DFTILEDLIGHTING_VARIANT == 0
#	include "DFTiledLighting/DepthBoundsCS.hlsli"
#elif DFTILEDLIGHTING_VARIANT == 3
#	include "DFTiledLighting/TileCullCS.hlsli"
#else

#	include "FO4/TruePBRConsumer.hlsli"
#	if defined(VANILLA_PBR)
#		include "FO4/VanillaPBR.hlsli"
#	endif
#	include "FO4/ShaderFixes.hlsli"
#	include "FO4/SphereMapNormal.hlsli"
#	include "FO4/HairFilmConsumer.hlsli"
#	include "FO4/HairSpecularConsumer.hlsli"
#	include "FO4/LocalContactConsumer.hlsli"
#	include "FO4/GrassLightingConsumer.hlsli"
#	ifdef LIGHT_LIMIT_FIX
#		include "FO4/LightLimitFixConsumer.hlsli"
StructuredBuffer<LightLimitFix::Light> LightLimitFixLights : register(t8);
#	endif

cbuffer TiledLightingParameters : register(b0)
{
#	if DFTILEDLIGHTING_VARIANT == 1
	float4 TiledParams[4];
#	else
	float4 TiledParams[7];
#	endif
};

cbuffer DeferredPerFrame : register(b12)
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
};

Texture2D<float4> MainDepth : register(t0);
Texture2D<float4> GBufferAlbedo : register(t1);
Texture2D<float4> GBufferNormal : register(t2);
Texture2D<float4> GBufferMaterial : register(t4);

struct TiledLight
{
	uint Flags;
	float4 PositionRadius;
	float3 Color;
	float3 Attenuation;
	float Padding;
};

struct TileLightList
{
	uint Count;
	uint Indices[127];
};

StructuredBuffer<TiledLight> Lights : register(t6);
StructuredBuffer<TileLightList> TileLists : register(t7);
RWTexture2D<float4> DiffuseOutput : register(u0);
RWTexture2D<float4> SpecularOutput : register(u1);

float3 DecodeOctahedralNormal(float2 encoded)
{
	float2 octahedral = FO4GBuffer::UnpackSphereMapXY(encoded);
	float lengthSquared = dot(octahedral, octahedral);
	float2 reconstruction =
		1.0 - lengthSquared * float2(0.25, 0.5);
	float scale = sqrt(reconstruction.x);
	float2 decodedXY = octahedral * scale;
	float decodedZ = -reconstruction.y;
	return float3(decodedXY, decodedZ);
}

#	if DFTILEDLIGHTING_VARIANT == 2
#		include "FO4/AmbientConsumer.hlsli"
float3 EvaluateAmbientGradient(float3 direction)
{
	float4 directionH = float4(direction, 1.0);
	float3 encoded;
	encoded.x = dot(TiledParams[4], directionH);
	encoded.y = dot(TiledParams[5], directionH);
	encoded.z = dot(TiledParams[6], directionH);
	return exp2(log2(ShaderFixes::LogInput(encoded)) * 2.2);
}
#	endif

// The loop's LLF record joins the call only when LLF declares its type.
#	ifdef LIGHT_LIMIT_FIX
#		define TILED_LLF_PARAM , LightLimitFix::Light lightData
#		define TILED_LLF_ARG , lightData
#	else
#		define TILED_LLF_PARAM
#		define TILED_LLF_ARG
#	endif
float LightAttenuation(TiledLight light, float distanceSquared TILED_LLF_PARAM)
{
	float normalizedDistance = saturate(
		sqrt(distanceSquared) / light.PositionRadius.w);
	// OG key 1 multiplies in the key-2 operand order.
	float falloffPower =
		exp2(
#	if DFTILEDLIGHTING_VARIANT == 2 || defined(OG)
			light.Attenuation.z *
			log2(normalizedDistance));
#	else
			log2(normalizedDistance) *
			light.Attenuation.z);
#	endif
	float falloff = saturate(
		light.Attenuation.y * falloffPower +
		light.Attenuation.x);
	float attenuation =
		exp2(log2(1.0 - falloff) * 2.2);
#	ifdef LIGHT_LIMIT_FIX
	// FO4: t8 uses the same accepted-append index as native t6.
	attenuation = FO4LightLimitFix::GetAttenuation(
		lightData, sqrt(distanceSquared), attenuation);
#	endif
	return attenuation;
}

void ShadeTiledPixel(uint tileIndex, uint2 pixel)
{
	float3 diffuseAccum = 0.0;
	float3 specularAccum = 0.0;

#	if DFTILEDLIGHTING_VARIANT == 2
	float depth = MainDepth.Load(uint3(pixel, 0)).x;
	bool nearDepth = depth <= 0.01;
	float linearDepth;
	float4 reprojection0;
	float4 reprojection1;
	float4 reprojection2;
	float4 reprojection3;
	if (nearDepth) {
		linearDepth = depth * 100.0;
		reprojection0 = FirstPersonClipToView[0];
		reprojection1 = FirstPersonClipToView[1];
		reprojection2 = FirstPersonClipToView[2];
		reprojection3 = FirstPersonClipToView[3];
	} else {
		linearDepth = depth * 1.01 - 0.01;
		reprojection0 = ClipToView[0];
		reprojection1 = ClipToView[1];
		reprojection2 = ClipToView[2];
		reprojection3 = ClipToView[3];
	}
	float2 pixelFloat = (float2)pixel;
	float4 ndcParts =
		TiledParams[3].xxyy * pixelFloat.xxyy;
	ndcParts.z = 1.0 - ndcParts.z;
	float2 ndc = ndcParts.xz * 2.0 - 1.0;
	float4 projected = float4(ndc, linearDepth, 1.0);
	float4 positionH;
	positionH.x = dot(reprojection0, projected);
	positionH.y = dot(reprojection1, projected);
	positionH.z = dot(reprojection2, projected);
	positionH.w = dot(reprojection3, projected);
	float3 positionView = positionH.xyz / positionH.www;

	float3 normalView = DecodeOctahedralNormal(
		GBufferNormal.Load(uint3(pixel, 0)).xy);
	float4 viewData;
	viewData.x = rsqrt(dot(-positionView, -positionView));
	viewData.yzw = -positionView * viewData.x;
	float positionViewInverseLength = viewData.x;
	float3 viewDirection = viewData.yzw;
	float4 materialStored = GBufferMaterial.Load(uint3(pixel, 0));
	float4 material = ShaderFixes::VanillaMaterial(materialStored);
	FO4_TRUE_PBR_DECODE(pbr, float2(pixel), material, normalView, positionView);
	FO4_TRUE_PBR_OVERRIDE(pbr, material.yz, 0.0);
	FO4_HAIR_DECODE(hair, float2(pixel), materialStored);
	FO4_HAIR_FILM_DECODE(hairFilm, float2(pixel), materialStored.w, normalView);

	bool materialOne = abs(material.w * 255.0 - 1.0) < 0.25;
	float materialSpecular = materialOne ? 0.0 : material.y;
	FO4_TRUE_PBR_SKYLIGHTING_SET(pbr, float2(pixel), positionView, normalView);
	diffuseAccum = FO4Ambient::Diffuse(EvaluateAmbientGradient(normalView), normalView, positionView);
	FO4_TRUE_PBR_AMBIENT(pbr, diffuseAccum, float2(pixel), normalView, positionView);
	FO4_HAIR_AMBIENT(hair, diffuseAccum, float2(pixel), positionView, EvaluateAmbientGradient);
	FO4_HAIR_FILM_AMBIENT(hairFilm, diffuseAccum, positionView);

	float normalDotView = dot(normalView, viewDirection);
	float3 reflectionDirection =
		2.0 * normalDotView * normalView - viewDirection;
	float oneMinusNormalDotView = 1.0 - saturate(normalDotView);
	float ambientExponent = 3.0 - material.x;
	float oneMinusNormalDotViewLog =
		log2(oneMinusNormalDotView);
	float ambientSpecularFactor =
		exp2(ambientExponent * oneMinusNormalDotViewLog) * 0.25;

	float3 ambientReflection =
		FO4Ambient::Specular(EvaluateAmbientGradient(reflectionDirection));
	ambientReflection *= ambientSpecularFactor;
	ambientReflection *= materialSpecular;
	specularAccum = ambientReflection;
#	endif

	uint lightCount = TileLists[tileIndex].Count;
	if (lightCount != 0) {
#	if DFTILEDLIGHTING_VARIANT == 1
		float depth = MainDepth.Load(uint3(pixel, 0)).x;
		bool nearDepth = depth <= 0.01;
		float linearDepth;
		float4 reprojection0;
		float4 reprojection1;
		float4 reprojection2;
		float4 reprojection3;
		if (nearDepth) {
			linearDepth = depth * 100.0;
			reprojection0 = FirstPersonClipToView[0];
			reprojection1 = FirstPersonClipToView[1];
			reprojection2 = FirstPersonClipToView[2];
			reprojection3 = FirstPersonClipToView[3];
		} else {
			linearDepth = depth * 1.01 - 0.01;
			reprojection0 = ClipToView[0];
			reprojection1 = ClipToView[1];
			reprojection2 = ClipToView[2];
			reprojection3 = ClipToView[3];
		}
		float2 pixelFloat = (float2)pixel;
		float4 ndcParts =
			TiledParams[3].xxyy * pixelFloat.xxyy;
		ndcParts.z = 1.0 - ndcParts.z;
		float2 ndc = ndcParts.xz * 2.0 - 1.0;
		float4 projected = float4(ndc, linearDepth, 1.0);
		float4 positionH;
		positionH.x = dot(reprojection0, projected);
		positionH.y = dot(reprojection1, projected);
		positionH.z = dot(reprojection2, projected);
		positionH.w = dot(reprojection3, projected);
		float3 positionView = positionH.xyz / positionH.www;

		float3 normalView = DecodeOctahedralNormal(
			GBufferNormal.Load(uint3(pixel, 0)).xy);
		float positionViewInverseLength =
			rsqrt(dot(-positionView, -positionView));
		float3 viewDirection =
			-positionView * positionViewInverseLength;
		float4 materialStored = GBufferMaterial.Load(uint3(pixel, 0));
		float4 material = ShaderFixes::VanillaMaterial(materialStored);
		FO4_TRUE_PBR_DECODE(pbr, float2(pixel), material, normalView, positionView);
		FO4_HAIR_DECODE(hair, float2(pixel), materialStored);
		FO4_HAIR_FILM_DECODE(hairFilm, float2(pixel), materialStored.w, normalView);
#	endif

		float roughness = 1.0 - material.x;
#	if DFTILEDLIGHTING_VARIANT == 1
		float specularScale = material.y * 3.1415927;
		bool materialOne = abs(material.w * 255.0 - 1.0) < 0.25;
#	endif
		float albedoAlpha = GBufferAlbedo.Load(uint3(pixel, 0)).w;
#	if defined(VANILLA_PBR)
		VanillaPBR::Reflection reflection = VanillaPBR::LoadReflection(pixel);
#	endif
		float specularExponent = exp2(material.x * 10.0 + 1.0);
		lightCount = min(lightCount, 127u);

		float materialNormalDotView = dot(ShaderFixes::HairDirection(materialStored), viewDirection);
		float materialViewSine =
			sqrt(1.0 - min(materialNormalDotView * materialNormalDotView, 1.0));
		float normalDotView = dot(normalView, viewDirection);

#	if DFTILEDLIGHTING_VARIANT == 2
		float rimExponent =
			oneMinusNormalDotViewLog * 0.01;
#	endif
		float sinPrimary;
		float cosPrimary;
		float sinSecondary;
		float cosSecondary;
		sincos(HairSpecularShift.y, sinPrimary, cosPrimary);
		sincos(HairSpecularShift.x, sinSecondary, cosSecondary);

		float3 viewTangent =
			viewDirection - normalView * normalDotView;
		float oneMinusNormalDotViewSquared =
			1.0 - normalDotView * normalDotView;
		float normalDotViewSaturated = saturate(normalDotView);
		float specularNormalization =
			(specularExponent + 2.0) * 0.15915494;
		float inverseNormalDotView = 1.0 / normalDotViewSaturated;
#	if DFTILEDLIGHTING_VARIANT == 2
		float specularScale = materialSpecular * 3.1415927;
		float rimView = exp2(rimExponent);
#	else
		float rimView =
			exp2(log2(1.0 - normalDotViewSaturated) * 0.01);
#	endif

		FO4_TRUE_PBR_PREPARE(pbr, normalView, viewDirection);
		FO4_LOCAL_CONTACT_DECODE(contact, FO4_LOCAL_CONTACT_ANY_LIGHT, float2(pixel), depth, positionView.z, materialStored.w);
		FO4_GRASS_CLUMP_DECODE(clump, float2(pixel), materialStored.w);
		[loop] for (uint i = 0; i < lightCount; ++i)
		{
			TiledLight light = Lights[TileLists[tileIndex].Indices[i]];
#	ifdef LIGHT_LIMIT_FIX
			LightLimitFix::Light lightData = (LightLimitFix::Light)0;
			[branch] if (FO4SharedData::EnabledLightLimitFix != 0)
			{
				lightData = LightLimitFixLights[TileLists[tileIndex].Indices[i]];
				light.Color = FO4LightLimitFix::GetColor(light.Color, lightData);
			}
#	endif
			float3 toLight = light.PositionRadius.xyz - positionView;
			float distanceSquared = dot(toLight, toLight);
			float3 diffuse = light.Color;
			float3 specular = 0.0;
#	ifdef SHADER_FIXES
			float attenuation = LightAttenuation(light, distanceSquared TILED_LLF_ARG);
			// A zero attenuation zeroes every term the light adds.
			[branch] if (attenuation == 0.0) continue;
#	endif

			if ((light.Flags & 8u) == 0) {
				bool ignoreRim = (light.Flags & 4u) != 0;
				float inverseDistance = rsqrt(distanceSquared);
				float3 lightDirection = toLight * inverseDistance;
				float normalDotLight = dot(normalView, lightDirection);
#	ifdef SHADER_FIXES
				// Back-facing terms all scale by saturate(N.L), except on hair and PBR.
				bool litFromBehind = materialOne;
				FO4_TRUE_PBR_OVERRIDE(pbr, litFromBehind, true);
				[branch] if (!litFromBehind && normalDotLight <= 0.0) continue;
#	endif
				FO4_LOCAL_CONTACT_FACE(contact, lightData.lightFlags, lightDirection);
				FO4_GRASS_CLUMP_SCALE(clump, lightDirection, light.Color);
				float normalDotLightPositive = max(normalDotLight, 0.0);
				float3 normalDotLightSaturated =
					min(normalDotLightPositive.xxx, 1.0.xxx);

				if (materialOne) {
					float materialNormalDotLight =
						dot(ShaderFixes::HairDirection(materialStored), lightDirection);
					float materialLightSine =
						sqrt(1.0 - min(
									   materialNormalDotLight * materialNormalDotLight,
									   1.0));

					float primary =
						-materialNormalDotLight * cosPrimary -
						materialLightSine * sinPrimary;
					float primaryPerpendicular =
						sqrt(1.0 - primary * primary);
					float primaryVisibility = max(
						primary * materialNormalDotView +
							materialViewSine * primaryPerpendicular,
						0.0);
					float primaryPower =
						exp2(log2(primaryVisibility) * HairSpecularScaleAndPower.w);
					float primaryIntensity = saturate(
						HairSpecularScaleAndPower.z * primaryPower +
						normalDotLightPositive);
					primaryIntensity = min(albedoAlpha, primaryIntensity);
					diffuse = light.Color * primaryIntensity;

					[branch] if ((light.Flags & 16u) != 0)
					{
						float secondary =
							-materialNormalDotLight * cosSecondary -
							materialLightSine * sinSecondary;
						float secondaryPerpendicular =
							sqrt(1.0 - secondary * secondary);
						float secondaryVisibility = max(
							secondary * materialNormalDotView +
								materialViewSine * secondaryPerpendicular,
							0.0);
						float secondaryPower =
							exp2(
								log2(secondaryVisibility) *
								HairSpecularScaleAndPower.y) *
							HairSpecularScaleAndPower.x;
						specular =
							light.Color * secondaryPower *
							normalDotLightSaturated.z;
					}
					else
					{
						specular = 0.0;
					}
				} else if (FO4_TRUE_PBR_NATIVE_BRDF(pbr)) {
					float activeRoughness =
						(light.Flags & 2u) != 0 ? 0.0 : roughness;
					float3 diffuseFactors;
					[branch] if (activeRoughness != 0.0)
					{
						float3 lightTangent =
							lightDirection -
							normalView * normalDotLight;
						float tangentDot =
							dot(viewTangent, lightTangent);

						float roughnessSquared =
							activeRoughness * activeRoughness;
						float2 visibilityRatios =
							roughnessSquared.xx /
							(roughnessSquared.xx +
								float2(0.57, 0.09));
						float visibilityA = visibilityRatios.x;
						float visibilityB = visibilityRatios.y;
						visibilityA =
							1.0 - 0.5 * visibilityA;
						visibilityB *= 0.45;
						float tangentSine = sqrt(saturate(
							oneMinusNormalDotViewSquared *
							(1.0 - normalDotLight * normalDotLight)));
						float tangentRatio =
							tangentSine /
							max(normalDotView, normalDotLight);
						float visibility =
							visibilityB * max(tangentDot, 0.0) *
								tangentRatio +
							visibilityA;
						diffuseFactors = ShaderFixes::LitOnly(
							normalDotLight, normalDotLightPositive * visibility);
					}
					else
					{
						diffuseFactors = normalDotLightSaturated;
					}
					diffuse = light.Color * diffuseFactors;

					[branch] if ((light.Flags & 16u) != 0)
					{
						// clang-format off
#	if defined(VANILLA_PBR)
						[branch] if (VanillaPBR::UseGGX(float2(pixel))) {
						specular = light.Color * VanillaPBR::Evaluate(normalView, viewDirection, lightDirection,
													 material.x, material.y, false, 0.0, material.w, reflection);
						} else {
#	endif
						float3 halfway =
							lightDirection -
							positionView * positionViewInverseLength;
						halfway *= rsqrt(dot(halfway, halfway));
						float viewDotHalf =
							saturate(dot(viewDirection, halfway));
						float normalDotHalf =
							saturate(dot(halfway, normalView));
						float distribution =
							specularNormalization *
							exp2(
								log2(normalDotHalf) *
								specularExponent);

						float viewDotHalfNonnegative =
							max(viewDotHalf, 1.1920929e-07);
						float minimumNormal =
							min(
								normalDotLightSaturated.z,
								normalDotViewSaturated);
						float twiceNormalDotHalf =
							normalDotHalf + normalDotHalf;
						bool usePeakRatio =
							viewDotHalfNonnegative >=
							minimumNormal * twiceNormalDotHalf;
						bool useUnityRatio =
							normalDotViewSaturated == minimumNormal;
						float ratio =
							useUnityRatio ?
								1.0 :
								normalDotLightSaturated.z /
									normalDotViewSaturated;
						float geometry =
							twiceNormalDotHalf * ratio /
							viewDotHalfNonnegative;
						geometry =
							usePeakRatio ?
								geometry :
								inverseNormalDotView;

						float oneMinusViewDotHalf =
							1.0 - viewDotHalf;
						float oneMinusViewDotHalfSquared =
							oneMinusViewDotHalf *
							oneMinusViewDotHalf;
						float oneMinusViewDotHalfFourth =
							oneMinusViewDotHalfSquared *
							oneMinusViewDotHalfSquared;
						float oneMinusViewDotHalfFifth =
							oneMinusViewDotHalf *
							oneMinusViewDotHalfFourth;
						float fresnel =
							(1.0 - oneMinusViewDotHalfFifth) *
								0.2 +
							oneMinusViewDotHalfFifth;
						fresnel = min(fresnel, 1.0);

						float specularMagnitude =
							fresnel * geometry * distribution;
						specularMagnitude *= 0.25;
						specularMagnitude =
							min(specularMagnitude, 15.0);
						specularMagnitude *= specularScale;
						specular =
							light.Color *
							specularMagnitude *
							normalDotLightSaturated.z;
#	if defined(VANILLA_PBR)
						}
#	endif
						// clang-format on
					}
					else
					{
						specular = 0.0;
					}
				}

				FO4_LOCAL_CONTACT_FACE_SCALE(diffuse);
				FO4_LOCAL_CONTACT_FACE_SCALE(specular);
				// FO4: flag 16 mirrors the raster specular choice.
				FO4_TRUE_PBR_DIRECT(pbr, normalView, viewDirection, lightDirection, light.Color, (light.Flags & 16u) != 0, diffuse, specular);
				FO4_TRUE_PBR_OVERRIDE(pbr, ignoreRim, true);
				[branch] if (!ignoreRim)
				{
					float rim = saturate(
						dot(viewDirection, -lightDirection));
					rim *= rimView;
					rim *= normalDotLightSaturated.z;
					rim *= roughness;
					FO4_LOCAL_CONTACT_FACE_SCALE(rim);
					diffuse += light.Color * rim;
				}
				FO4_HAIR_LIGHT(hair, diffuse, specular, float2(pixel), positionView, lightDirection, light.Color, (light.Flags & 16u) != 0);
				FO4_HAIR_FILM_LIGHT(hairFilm, FO4_HAIR_NATIVE_LOBES(hair), diffuse, specular, positionView, lightDirection, light.Color, (light.Flags & 16u) != 0);
			} else {
				specular = 0.0;
				FO4_GRASS_CLUMP_SCALE(clump, toLight * rsqrt(distanceSquared), diffuse);
				FO4_TRUE_PBR_OVERRIDE(pbr, diffuse, diffuse * pbr.material.BaseColor);
			}

#	ifndef SHADER_FIXES
			float attenuation = LightAttenuation(light, distanceSquared TILED_LLF_ARG);
#	endif

			FO4_LOCAL_CONTACT_SHADOW(contact, lightData.lightFlags, attenuation);
			diffuseAccum += diffuse * attenuation;
			specularAccum += specular * attenuation;
		}
	}

	diffuseAccum *= TiledParams[2].y * 0.333333343;
	float4 diffuseOutput = float4(diffuseAccum, 0.0);
	float4 specularOutput = float4(specularAccum, 0.0);
	DiffuseOutput[pixel] = diffuseOutput;
	SpecularOutput[pixel] = specularOutput;
}

[numthreads(8, 8, 1)] void main(uint3 groupId : SV_GroupID, uint3 groupThreadId : SV_GroupThreadID) {
	uint tileIndex = groupId.y * (uint)TiledParams[2].z + groupId.x;
#	if defined(OG)
	// OG 1.10.163 shades each pixel inside a one-row [loop] its kernels keep; only the schedule differs.
	uint2 basePixel = groupId.xy * 8 + groupThreadId.xy;
	[loop] for (uint row = 0; row < 1; ++row)
		ShadeTiledPixel(tileIndex, basePixel + uint2(0, row));
#	else
	ShadeTiledPixel(tileIndex, groupId.xy * 8 + groupThreadId.xy);
#	endif
}

#endif
