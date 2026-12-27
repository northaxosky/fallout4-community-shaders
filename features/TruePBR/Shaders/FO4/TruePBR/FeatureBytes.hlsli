#ifndef FO4_TRUE_PBR_FEATURE_BYTES_HLSLI
#define FO4_TRUE_PBR_FEATURE_BYTES_HLSLI

// FO4: 8 unused G-buffer bytes hold 1 - sample, so a missing map writes 0.
namespace TruePBRFeatureBytes
{
	struct Samples
	{
		float4 features0;  // RGB gamma encoded
		// Fuzz RGB, coat or thin view normal XY, or TruePBRGlint::Encode.
		float4 features1;
	};

	void Pack(Samples a_samples, inout float4 a_albedo, inout float4 a_environment, inout float4 a_material, inout float4 a_aux)
	{
		const float4 features0 = 1.0 - saturate(a_samples.features0);
		const float4 features1 = 1.0 - saturate(a_samples.features1);
		a_albedo.w = features0.x;
		a_environment.w = features0.y;
		a_aux.w = features0.z;
		a_material.y = features0.w;
		a_material.z = features1.x;
		a_aux.y = features1.y;
		a_environment.y = features1.z;
		a_environment.z = features1.w;
	}

	Samples Unpack(float4 a_albedo, float4 a_environment, float4 a_material, float4 a_aux)
	{
		Samples samples;
		samples.features0 = 1.0 - float4(a_albedo.w, a_environment.w, a_aux.w, a_material.y);
		samples.features1 = 1.0 - float4(a_material.z, a_aux.y, a_environment.yz);
		return samples;
	}
}
#endif
