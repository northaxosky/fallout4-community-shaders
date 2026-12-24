#include "ENBAdaptation.h"

#include "../EffectManager.h"
#include "../SettingManager.h"
#include "../TextureManager.h"

#include "Render/Engine.h"

void ENBAdaptation::Execute()
{
	const auto [texturePreviousName, textureAdaptationName] = GetTextureNames();
	const bool hasHistory = outputTextureName != nullptr;
	outputTextureName = nullptr;

	auto& textureManager = TextureManager::GetSingleton();

	auto* currentSRV = textureManager.GetDownsampleTextureBlurry();
	if (!currentSRV) {
		return;
	}

	SetShaderResourceVariable("TextureCurrent", currentSRV);

	// Without Downsample, Draw can still sample the scene directly
	if (textureCurrent.texture && ExecuteTechnique("Downsample", textureCurrent))
		SetShaderResourceVariable("TextureCurrent", textureCurrent.srv.get());

	// Set input texture (previous frame's adaptation value)
	auto* texturePrevious = textureManager.GetCommonTexture(texturePreviousName);
	if (!texturePrevious || !texturePrevious->rtv) {
		return;
	}
	if (!hasHistory) {
		static constexpr float neutral[4] = { 1.0f };
		cs::engine::GetImmediateContext()->ClearRenderTargetView(texturePrevious->rtv.get(), neutral);
	}
	SetShaderResourceVariable("TexturePrevious", texturePrevious->srv.get());

	// Execute adaptation technique, writing to output texture
	auto* textureAdaptation = textureManager.GetCommonTexture(textureAdaptationName);
	if (!textureAdaptation) {
		return;
	}
	if (ExecuteTechnique("Draw", *textureAdaptation))
		outputTextureName = textureAdaptationName;
	// FO4: Fallout 4 presets can switch Draw off through its UIBinding to hold the exposure, so the last result stays the output.
	else if (hasHistory)
		outputTextureName = texturePreviousName;
}

std::pair<const char*, const char*> ENBAdaptation::GetTextureNames() const
{
	const bool swap = outputTextureName && std::string_view(outputTextureName) == "TextureAdaptationSwap";
	return swap ? std::pair{ "TextureAdaptationSwap", "TextureAdaptation" } : std::pair{ "TextureAdaptation", "TextureAdaptationSwap" };
}

ID3D11ShaderResourceView* ENBAdaptation::GetOutputSRV() const
{
	if (!outputTextureName)
		return nullptr;
	auto* texture = TextureManager::GetSingleton().FindCommonTexture(outputTextureName);
	return texture ? texture->srv.get() : nullptr;
}

void ENBAdaptation::UpdateEffectVariables()
{
	auto& settingManager = SettingManager::GetSingleton();

	if (!idsCached) {
		idForceMinMax = settingManager.GetSettingID("ForceMinMaxValues", "ADAPTATION");
		idAdaptTime = settingManager.GetSettingID("AdaptationTime", "ADAPTATION");
		idAdaptMin = settingManager.GetSettingID("AdaptationMin", "ADAPTATION");
		idAdaptMax = settingManager.GetSettingID("AdaptationMax", "ADAPTATION");
		idAdaptSens = settingManager.GetSettingID("AdaptationSensitivity", "ADAPTATION");
		idsCached = true;
	}

	auto forceMinMaxValues = settingManager.GetValue<bool>(idForceMinMax);

	float adaptationTime = settingManager.GetValue<float>(idAdaptTime);
	// FO4: the frame time is the chain's own Timer.w, a wall-clock delta.
	float deltaTime = EffectManager::GetSingleton().GetCommonData().timer[3];

	float4 adaptationParameters{};
	adaptationParameters.x = !forceMinMaxValues ? 0.0f : settingManager.GetValue<float>(idAdaptMin);
	adaptationParameters.y = !forceMinMaxValues ? 65535.0f : settingManager.GetValue<float>(idAdaptMax);
	adaptationParameters.z = settingManager.GetValue<float>(idAdaptSens);
	adaptationParameters.w = outputTextureName && adaptationTime > 0.0f ? std::clamp(deltaTime / adaptationTime, 0.0f, 1.0f) : 1.0f;

	SetVectorVariable("AdaptationParameters", &adaptationParameters, sizeof(adaptationParameters));
}

void ENBAdaptation::CreateEffectTextures()
{
	outputTextureName = nullptr;
	textureCurrent = CreateTexture(16, 16, DXGI_FORMAT_R32_FLOAT, "ENBAdaptation::TextureCurrent");
}
