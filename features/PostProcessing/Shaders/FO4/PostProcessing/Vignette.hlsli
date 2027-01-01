#ifndef FO4_POST_VIGNETTE
#define FO4_POST_VIGNETTE

// Skyrim Vignette uses a focal length relative to image width and a squeezed height.
float VignetteFactor(float2 uv, float3 lens)
{
	float2 offset = (uv - 0.5) * float2(1.0, lens.y);
	float focal = max(lens.x, 1e-4);
	float cosView = focal * rsqrt(dot(offset, offset) + focal * focal);
	return pow(abs(cosView), lens.z);
}

#endif
