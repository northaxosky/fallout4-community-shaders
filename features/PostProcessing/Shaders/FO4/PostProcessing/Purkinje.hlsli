// Skyrim CS PostProcessing/Composite. FO4 mixes the two exposure estimates before applying this response.
namespace Scotopic
{
	// https://www.ncbi.nlm.nih.gov/pmc/articles/PMC2630540/pdf/nihms80286.pdf
	// Simulates the blue shift of human vision under low light conditions.
	// Applied AFTER compositing, on the final perceived (exposed) image.

	static const float4x3 RGB2LMSR_MATRIX = float4x3(
												0.31670331, 0.70299344, 0.08120592,
												0.10129085, 0.72118661, 0.12041039,
												0.01451538, 0.05643031, 0.53416779,
												0.01724063, 0.60147464, 0.40056206) *
	                                        24.303;

	static const float3x3 LMS2RGB_MATRIX = float3x3(
											   4.57829597, -4.48749114, 0.31554848,
											   -0.63342362, 2.03236026, -0.36183302,
											   -0.05749394, -0.09275939, 1.90172089) /
	                                       24.303;

	float4 RGB2LMSR(float3 c)
	{
		return mul(RGB2LMSR_MATRIX, c);
	}

	float3 LMS2RGB(float3 c)
	{
		return mul(LMS2RGB_MATRIX, c);
	}

	static const float3 m = float3(0.63721, 0.39242, 1.6064);
	static const float K = 45.0;
	static const float S = 10.0;
	static const float k3 = 0.6;
	static const float k5 = 0.2;
	static const float k6 = 0.29;
	static const float rw = 0.139;
	static const float p = 0.6189;
	static const float logExposure = 380.0f;
	static const float K_S = K / S;

	float3 PurkinjeShift(float3 c, float nightAdaptation)
	{
		if (nightAdaptation < 1e-5)
			return c;

		float4 lmsr = RGB2LMSR(c * logExposure);

		float3 lmsr_w_terms = float3(k5, k5, k6) * lmsr.w;
		float3 denominator = 1 + (.33 / m) * (lmsr.xyz + lmsr_w_terms);
		float3 g = rsqrt(denominator);

		float g_x_over_m_x = g.x / m.x;
		float g_y_over_m_y = g.y / m.y;
		float g_z_over_m_z = g.z / m.z;
		float k5_lmsr_w = k5 * lmsr.w;

		float rc_gr = K_S * ((1.0 + rw * k3) * g_y_over_m_y - (k3 + rw) * g_x_over_m_x) * k5_lmsr_w;
		float rc_by = K_S * (k6 * g_z_over_m_z - k3 * (p * k5 * g_x_over_m_x + (1.0 - p) * k5 * g_y_over_m_y)) * lmsr.w;
		float rc_lm = K * (p * g_x_over_m_x + (1.0 - p) * g_y_over_m_y) * k5_lmsr_w;

		float half_rc_gr = 0.5 * rc_gr;
		float3 lms_gain = float3(-half_rc_gr + 0.5 * rc_lm, half_rc_gr + 0.5 * rc_lm, rc_by + rc_lm) * nightAdaptation;

		return LMS2RGB(lmsr.rgb + lms_gain) / logExposure;
	}
}
