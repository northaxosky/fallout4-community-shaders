// Display-only: turns one raw SSGI buffer into a picture for the menu.
#include "Common/Color.hlsli"
#include "Common/FrameBuffer.hlsli"
#include "Common/GBuffer.hlsli"
#include "Common/Spherical Harmonics/SphericalHarmonics.hlsli"
#include "ScreenSpaceGI/common.hlsli"

RWTexture2D<float4> OutputTexture : register(u0);

#if defined(PREVIEW_BOUNCE)
Texture2D<float4> Luma : register(t0);
Texture2D<float2> Chroma : register(t1);
Texture2D<float4> Normal : register(t2);
#elif defined(PREVIEW_RADIANCE)
Texture2D<float3> Radiance : register(t0);
#elif defined(PREVIEW_DEPTH)
Texture2D<float> Depth : register(t0);
#elif defined(PREVIEW_NORMALS)
Texture2D<float4> Normal : register(t0);
#elif defined(PREVIEW_HISTORY)
Texture2D<float> AccumulatedFrames : register(t0);
#endif

// Compresses unbounded linear light into the visible range.
float3 Displayable(float3 light)
{
	light = max(light, 0);
	return pow(light / (1 + light), 1 / 2.2);
}

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	float3 color = 0;
	if (all(pixel < uint2(FrameDim))) {
		const uint2 workingPixel = (pixel + 0.5) * OUT_FRAME_DIM * RcpFrameDim;
#if defined(PREVIEW_BOUNCE)
		const float3 normalWS = normalize(ViewToWorldVector(GBuffer::DecodeNormal(Normal[pixel].xy), FrameBuffer::CameraViewInverse));
		const float luma = max(0, SphericalHarmonics::FuncProductIntegral(Luma[pixel], SphericalHarmonics::EvaluateCosineLobe(normalWS)) / Math::PI);
		color = Displayable(Color::YCoCgToRGB(float3(luma, Chroma[pixel])));
#elif defined(PREVIEW_RADIANCE)
		color = Displayable(Radiance[workingPixel]);
#elif defined(PREVIEW_DEPTH)
		color = sqrt(saturate(Depth[pixel] / DepthFadeRange.y));
#elif defined(PREVIEW_NORMALS)
		color = GBuffer::DecodeNormal(Normal[pixel].xy) * 0.5 + 0.5;
#elif defined(PREVIEW_HISTORY)
		color = saturate(AccumulatedFrames[workingPixel] * 255 / MaxAccumFrames);
#endif
	}
	OutputTexture[pixel] = float4(color, 1);
}
