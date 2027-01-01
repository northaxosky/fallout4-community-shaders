#include "ENBEffectPrePass.h"

#include "../EffectManager.h"
#include "../TextureManager.h"

void ENBEffectPrePass::Execute()
{
	auto& textureManager = TextureManager::GetSingleton();
	auto& effectManager = EffectManager::GetSingleton();

	auto textureHDRTemp = textureManager.GetCommonTexture("TextureHDRTemp");
	auto textureHDRTemp2 = textureManager.GetCommonTexture("TextureHDRTemp2");
	auto& textureOriginal = effectManager.textureOriginal;

	if (!textureHDRTemp || !textureHDRTemp2 || !textureOriginal.texture || !textureOriginal.srv) {
		return RejectPass();
	}

	auto [executed, inOutput, inTemp] = ExecuteTechniqueSequence(GetSelectedTechnique(), textureOriginal.srv.get(), *textureHDRTemp, *textureHDRTemp2);

	// FO4: the result becomes the scene every later stage reads.
	if (executed && (inOutput || inTemp)) {
		auto* result = inOutput ? textureHDRTemp : textureHDRTemp2;
		if (!effectManager.CopyToTarget(result->texture.get(), result->srv.get(), textureOriginal.texture.get(), textureOriginal.rtv.get()))
			return RejectPass();
	}
}

void ENBEffectPrePass::UpdateEffectVariables()
{
	SetShaderResourceVariable("TextureOriginal", EffectManager::GetSingleton().textureOriginal.srv.get());
}
