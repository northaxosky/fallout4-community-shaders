#include "Common/FrameBuffer.hlsli"
#include "Common/SharedData.hlsli"
#include "DynamicCubemaps/CubemapCommon.hlsli"
#include "FO4/Depth.hlsli"
#include "FO4/HairSpecular/Lighting.hlsli"
#include "FO4/TruePBR/Record.h"

Texture2D<float> DepthTexture : register(t0);
Texture2D<float4> ColorTexture : register(t1);
Texture2D<float4> AlbedoTexture : register(t2);
Texture2D<float4> DiffuseTexture : register(t3);
Texture2D<float4> TiledDiffuseTexture : register(t4);
Texture2D<float4> EmissiveTexture : register(t5);
Texture2D<float4> MaterialTexture : register(t6);
Texture2D<float4> SpecularTexture : register(t7);
Texture2D<float4> TiledSpecularTexture : register(t8);
RWTexture2DArray<float4> CapturePosition : register(u0);
RWTexture2DArray<float4> CaptureColor : register(u1);
RWTexture2DArray<float2> CaptureUV : register(u2);

cbuffer PrepareData : register(b0)
{
	row_major float4x4 InvProj;
}

[numthreads(8, 8, 1)] void main(uint3 texel : SV_DispatchThreadID) {
	CapturePosition[texel] = 0;
	CaptureColor[texel] = 0;
	CaptureUV[texel] = 0;
	uint width, height, faces;
	CapturePosition.GetDimensions(width, height, faces);
	// FO4 views down +Z; the host projection preserves upstream's visible cube directions.
	float3 viewDirection = FrameBuffer::WorldToView(GetCubemapSamplingVector(texel, float2(width, height)), false);
	float2 uv = FrameBuffer::ViewToUV(viewDirection, false);
	if (viewDirection.z <= 0.0 || !all(isfinite(uv)) || FrameBuffer::IsOutsideFrame(uv))
		return;

	uint depthWidth, depthHeight;
	DepthTexture.GetDimensions(depthWidth, depthHeight);
	// FO4: point-sampled; filtered depth across an edge is on neither surface.
	float2 renderSize = FrameBuffer::DynamicResolutionParams1.xy * float2(depthWidth, depthHeight);
	int3 sampleTexel = int3(min(uv * renderSize, renderSize - 1.0), 0);
#if defined(REFLECTIONS)
	bool excludeSky = false;
#else
	bool excludeSky = true;
#endif
	float depth = DepthTexture.Load(sampleTexel);
	// FO4: first person occupies the near depth partition.
	if ((excludeSky && depth >= 1.0) || FO4Depth::IsFirstPerson(depth))
		return;

	float3 positionView;
	// FO4's infinite far projection needs a finite sky position for upstream capture history.
	if (depth >= 1.0) {
		positionView = viewDirection / viewDirection.z * SharedData::CameraData.x;
	} else {
		float4 projected = mul(float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), FO4Depth::ProjectionDepth(depth, false), 1.0), InvProj);
		positionView = projected.xyz / projected.w;
	}
	if (positionView.z <= 16.5)
		return;

	float3 position = FrameBuffer::ViewToWorld(positionView, false) * 0.001;
	float3 radiance = ColorTexture.Load(sampleTexel).rgb;
	// FO4 has no diffuse-only main target; the composite's inputs exclude reflected light.
	if (depth < 1.0) {
		float3 diffuse = DiffuseTexture.Load(sampleTexel).rgb + TiledDiffuseTexture.Load(sampleTexel).rgb;
		const float materialClass = MaterialTexture.Load(sampleTexel).w;
		// FO4: PBR light holds its base color already.
		const float3 albedo = TruePBRRecord::IsClassTag(materialClass) ? 1.0 : AlbedoTexture.Load(sampleTexel).rgb;
		radiance = 3.0 * albedo * diffuse + EmissiveTexture.Load(sampleTexel).rgb;
		// FO4: Marschner hair keeps its direct light in the specular targets.
		[branch] if (FO4Hair::IsPixel(materialClass))
			radiance += SpecularTexture.Load(sampleTexel).rgb + TiledSpecularTexture.Load(sampleTexel).rgb;
	}
	if (!all(isfinite(position)) || !all(isfinite(radiance)))
		return;
	CapturePosition[texel] = float4(position, depth >= 1.0 ? 2.0 : 1.0);
	CaptureColor[texel] = float4(clamp(radiance, 0.0, 65504.0), 0);
	CaptureUV[texel] = uv;
}
