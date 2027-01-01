#include "Common/SharedData.hlsli"
#include "FO4/Depth.hlsli"
#include "FO4/GBuffer.hlsli"
#include "FO4/GBufferViews.hlsli"
#include "FO4/ScreenSpaceGI/Contracts.hlsli"
#include "FO4/SkinMaterial.hlsli"
#include "SubsurfaceScattering/SSSCommon.hlsli"

Texture2D<float2> Normal : register(t0);
Texture2D<float4> Material : register(t1);
Texture2D<float4> Albedo : register(t2);
Texture2D<float> SceneDepth : register(t3);
Texture2D<float4> Auxiliary : register(t4);
Texture2D<float3> Diffuse : register(t5);
Texture2D<float3> DiffuseTiled : register(t6);

RWTexture2D<float2> Mask : register(u0);
RWTexture2D<float2> ViewNormal : register(u1);
RWTexture2D<float4> AlbedoOut : register(u2);
RWTexture2D<float4> MainColor : register(u3);

[numthreads(8, 8, 1)] void main(uint2 pixel : SV_DispatchThreadID) {
	pixel += DispatchOrigin;
	// FO4: class 5 outside first person is skin.
	if (abs(Material[pixel].w * 255.0 - 5.0) >= 0.25 || FO4Depth::IsFirstPerson(SceneDepth[pixel])) {
		// Only Burley reads ViewNormal and AlbedoOut, and only under the mask.
		Mask[pixel] = 0.0;
		return;
	}
	// FO4: skin alpha is a cutout; Advanced Skin sets the amount.
	const uint record = PrepassRecordId::Unpack(FO4GBufferViews::F0.Load(int3(pixel, 0)).w);
	const float amount = FO4Skin::Enabled() ? FO4Skin::Settings(record).sssParams.z : 1.0;
	Mask[pixel] = float2(amount, Auxiliary[pixel].g);
	// FO4: spherical native normals become upstream's negated octahedral one.
	ViewNormal[pixel] = GBuffer::EncodeNormal(FO4GBuffer::DecodeViewNormal(Normal[pixel]));
	// FO4: native alpha is a material scalar; upstream's is opaque alpha.
	const float4 albedo = Albedo[pixel];
	AlbedoOut[pixel] = float4(albedo.rgb, 1.0);
	// FO4: the first composite added SSGI; the second one adds it after the blur.
	[branch] if (ScreenSpaceGI::GIActive)
	{
		float3 diffuse = Diffuse[pixel];
		if (ScreenSpaceGI::Tiled)
			diffuse += DiffuseTiled[pixel];
		MainColor[pixel] = float4(3.0 * albedo.rgb * diffuse, albedo.w);
	}
}
