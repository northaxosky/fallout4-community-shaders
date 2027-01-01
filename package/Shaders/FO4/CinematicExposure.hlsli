#ifndef FO4_CINEMATIC_EXPOSURE
#define FO4_CINEMATIC_EXPOSURE

// ISHDR's adapted luminance and image-space limits, in game order.
float CinematicExposure(float adaptedLuminance, float3 params)
{
	float exposure = params.z / (adaptedLuminance + 0.001);
	exposure = exposure < params.y ? params.y : exposure;
	return params.x < exposure ? params.x : exposure;
}

#endif
