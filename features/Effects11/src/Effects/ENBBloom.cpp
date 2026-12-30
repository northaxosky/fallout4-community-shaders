#include "ENBBloom.h"

#include "../EffectManager.h"
#include "../TextureManager.h"

void ENBBloom::Execute()
{
	hasOutput = false;
	auto& textureManager = TextureManager::GetSingleton();

	auto textureHDRTemp = textureManager.GetCommonTexture("TextureBloomTemp");
	auto textureBloom = textureManager.GetCommonTexture("TextureBloom");

	if (!textureHDRTemp || !textureBloom) {
		return RejectPass();
	}

	// Set dowsampled texture, typically the one used (use 1024x1024 mip)
	auto downsampledInputSRV = TextureManager::GetSingleton().GetDownsampleTexture();

	if (!downsampledInputSRV) {
		return RejectPass();
	}

	[[maybe_unused]] auto [executed, inOutput, inTemp] = ExecuteTechniqueSequence(GetSelectedTechnique(), downsampledInputSRV, *textureBloom, *textureHDRTemp);

	hasOutput = executed;
	if (executed && !inOutput) {
		textureManager.SwapTextures("TextureBloom", "TextureBloomTemp");
	}
}

void ENBBloom::UpdateEffectVariables()
{
	// Set dowsampled texture, typically the one used (use 1024x1024 mip)
	SetShaderResourceVariable("TextureDownsampled", TextureManager::GetSingleton().GetDownsampleTexture());

	// Set original texture, not typically used due to aliasing
	// FO4: the chain's scene copy stands where Skyrim read kMAIN.
	SetShaderResourceVariable("TextureOriginal", EffectManager::GetSingleton().textureOriginal.srv.get());
}