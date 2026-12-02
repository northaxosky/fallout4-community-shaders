// SPDX-License-Identifier: GPL-3.0-only

// Batched occlusion depth with the Utility PS RENDER_SHADOWMAP alpha test.

// The group's own diffuse view and sampler, as SetupMaterial binds them.
Texture2D<float4> BaseTex : register(t0);
SamplerState BaseSampler : register(s0);

struct PS_INPUT
{
	float4 Position: SV_Position;
	float2 TexCoord: TEXCOORD0;
	float VertexAlpha: TEXCOORD1;
	nointerpolation float AlphaRef: TEXCOORD2;
	nointerpolation uint Flags: TEXCOORD3;
};

void main(PS_INPUT input)
{
	float alphaValue = BaseTex.Sample(BaseSampler, input.TexCoord).w;
	// VC without TREE_ANIM: the texture alpha takes the vertex alpha twice.
	if (input.Flags & 1) {
		alphaValue = alphaValue * input.VertexAlpha;
		clip(alphaValue * input.VertexAlpha - input.AlphaRef);
	} else {
		clip(alphaValue - input.AlphaRef);
	}
}
