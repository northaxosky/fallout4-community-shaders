#ifndef FO4_POST_PROCESSING_BORDER
#define FO4_POST_PROCESSING_BORDER

Texture2D<float4> PostCamera : register(t84);
Texture2D<float> PostDepth : register(t85);

cbuffer PostOptics : register(b12)
{
	float4 BorderColor;
	float4 BorderScale;
	uint2 DepthSize;
	uint HasCamera;
};

// The border reads the resolved depth in output coordinates.
bool BorderPixel(float2 uv)
{
	if (uv.y < BorderScale.x || uv.y > 1 - BorderScale.y || uv.x < BorderScale.z || uv.x > 1 - BorderScale.w) {
		[branch] if (BorderColor.w == 0)
			return true;
		return PostDepth.Load(int3(min(uint2(uv * DepthSize), DepthSize - 1), 0)) > BorderColor.w;
	}
	return false;
}

bool ScreenPixel(float2 uv, out float3 color)
{
	color = BorderColor.rgb;
	if (BorderPixel(uv))
		return true;
	if (HasCamera) {
		color = PostCamera.Load(int3(min(uint2(uv * DepthSize), DepthSize - 1), 0)).rgb;
		return true;
	}
	return false;
}
#endif
