// SPDX-License-Identifier: GPL-3.0-only

// Distance from the land up to an object surface, drawn looking up from below.

Texture2D<float> LandDepth : register(t0);

// Mirrors TopDownMap.h.
static const float kHeightRange = 65536.0;
// Road sheets may dip this far under the land and still count.
static const float kLandTolerance = 4.0;

float main(float4 position : SV_Position, bool frontFace : SV_IsFrontFace) : SV_Target
{
	const float land = LandDepth.Load(int3(position.xy, 0));
	// Land depth counts down from the top of the range, this one up.
	const float height = (position.z + land - 1.0) * kHeightRange;
	if (land >= 1.0 || height < -kLandTolerance)
		discard;

	// Never zero, so the sign always holds the facing.
	const float distance = max(height, 1.0);
#ifdef TWO_SIDED
	return distance;
#else
	return frontFace ? distance : -distance;
#endif
}
