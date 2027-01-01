// From PostProcessing/Composite/composite.ps.hlsl. FO4's cinematic draw owns the
// low texture slots and b2, and provides the linear clamp sampler used here.
Texture2D<float> TexLocalExposureLog : register(t99);
Texture3D<float2> TexLuminanceGrid : register(t100);
Texture2D<float> TexBlurredLuminance : register(t101);

cbuffer LocalExposureCB : register(b8)
{
	float ManualExposure : packoffset(c0.x);
	float Strength : packoffset(c0.y);
	float HighlightContrast : packoffset(c0.z);
	float ShadowContrast : packoffset(c0.w);
	float DetailStrength : packoffset(c1.x);
	float BaseBlend : packoffset(c1.y);
	float MiddleGreyBias : packoffset(c1.w);
	float HighlightThreshold : packoffset(c2.x);
	float ShadowThreshold : packoffset(c2.y);
	float HighlightThresholdStrength : packoffset(c2.z);
	float ShadowThresholdStrength : packoffset(c2.w);
	uint InputWidth : packoffset(c3.x);
	uint InputHeight : packoffset(c3.y);
	float LogLuminanceMin : packoffset(c4.x);
	float LogLuminanceMax : packoffset(c4.y);
};

float RemapBaseContrast(float centeredBase)
{
	bool isHighlight = centeredBase >= 0.0;
	float magnitude = abs(centeredBase);
	float contrast = isHighlight ? HighlightContrast : ShadowContrast;
	float threshold = isHighlight ? HighlightThreshold : ShadowThreshold;
	float thresholdStrength = isHighlight ? HighlightThresholdStrength : ShadowThresholdStrength;

	// Preserve tones near middle grey, then release smoothly into the selected
	// base contrast. At full threshold strength the protected shoulder persists.
	float transitionWidth = rcp(max(1.0 - thresholdStrength, 1e-3));
	float release = smoothstep(threshold, threshold + transitionWidth, magnitude);
	float protectedOffset = min(magnitude, threshold) * (1.0 - release);
	float remappedMagnitude = magnitude * contrast + protectedOffset * (1.0 - contrast);

	if (isHighlight && magnitude > threshold)
		remappedMagnitude = max(remappedMagnitude, threshold);

	return isHighlight ? remappedMagnitude : -remappedMagnitude;
}

float ComputeLocalExposure(float3 sceneColor, float baseLogLuminance, float globalExposure, float exposedMiddleGrey)
{
	float logGlobalExposure = log2(max(globalExposure, asfloat(0x00800000)));
	float exposedBase = baseLogLuminance + logGlobalExposure;
	float middleGrey = log2(exposedMiddleGrey) + MiddleGreyBias;
	float centeredBase = exposedBase - middleGrey;
	float logAdjustment = RemapBaseContrast(centeredBase) - centeredBase;

	[branch] if (DetailStrength != 1.0)
	{
		float sceneLuminance = Color::RGBToLuminance(max(sceneColor, 0.0));
		float sceneLogLuminance = clamp(log2(max(sceneLuminance, exp2(LogLuminanceMin))), LogLuminanceMin, LogLuminanceMax);
		logAdjustment += (sceneLogLuminance - baseLogLuminance) * (DetailStrength - 1.0);
	}

	return exp2(clamp(logAdjustment * Strength, -8.0, 8.0));
}

float ResolveBaseLuminance(uint2 tid, SamplerState LinearSampler)
{
	float logLuminance = TexLocalExposureLog.Load(int3(tid, 0));
	float normalizedLog = saturate((logLuminance - LogLuminanceMin) / (LogLuminanceMax - LogLuminanceMin));
	float2 uv = (float2(tid) + 0.5) / float2(InputWidth, InputHeight);

	uint gridWidth, gridHeight, gridDepth;
	TexLuminanceGrid.GetDimensions(gridWidth, gridHeight, gridDepth);
	float3 gridUV;
	gridUV.xy = (float2(tid) + 0.5) / (64 * float2(gridWidth, gridHeight));
	gridUV.z = (normalizedLog * (gridDepth - 1) + 0.5) / gridDepth;

	float2 gridMoments = TexLuminanceGrid.SampleLevel(LinearSampler, gridUV, 0);
	float broadBase = TexBlurredLuminance.SampleLevel(LinearSampler, uv, 0);
	float bilateralBase = broadBase;
	if (gridMoments.y >= 0.001)
		bilateralBase = lerp(LogLuminanceMin, LogLuminanceMax, gridMoments.x / gridMoments.y);

	// Preserve the former R16F base-luminance store.
	return f16tof32(f32tof16(lerp(bilateralBase, broadBase, BaseBlend)));
}
