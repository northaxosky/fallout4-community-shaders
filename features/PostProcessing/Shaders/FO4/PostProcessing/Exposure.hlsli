#ifndef FO4_POST_EXPOSURE
#define FO4_POST_EXPOSURE

// Shared by the cinematic pixel shader and the physical lens compute passes.
// The mixed gain is global. Local exposure affects the scene only.
float MeterExposure(float exposure, float3 params, float adaptation, float2 range, float target,
                    float compensation, float strength, float imageSpace, out float meterTarget)
{
	meterTarget = target;
	// Fallout 4 has already blended the current weather and image-space modifiers.
	// FXC can optimise away isfinite under the game's shader flags.
	bool valid = all((asuint(params.xyz) & 0x7F800000u) != 0x7F800000u) && params.x > 0.0 && params.y >= 0.0 && params.x >= params.y && params.z > 0.0;
	float luminance = clamp(adaptation, range.x, range.y);
	if (strength >= 1.0 && (imageSpace <= 0.0 || !valid))
		return target * compensation / luminance;

	float metered = target / luminance;
	if (imageSpace > 0.0 && valid) {
		meterTarget = params.z;
		metered = clamp(meterTarget / (adaptation + 0.001), params.y, params.x);
	}
	// Mix in stops. Invalid game exposure must not leak into the fallback.
	if (strength < 1.0 && (imageSpace <= 0.0 || valid) && (asuint(exposure) & 0x7F800000u) != 0x7F800000u)
		metered = exp2(lerp(log2(max(exposure, 1e-6)), log2(metered), strength));
	return compensation * metered;
}

#endif
