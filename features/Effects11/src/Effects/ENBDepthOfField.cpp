#include "ENBDepthOfField.h"

#include "../EffectManager.h"
#include "../SettingManager.h"
#include "../TextureManager.h"

#include "Render/Engine.h"

static constexpr std::array<std::string_view, 3> FocusTechniques = { "Aperture", "ReadFocus", "Focus" };

bool ENBDepthOfField::Apply()
{
	ResetHistory();
	const bool applied = EffectBase::Apply();

	// Lowest name keeps the fallback deterministic across unordered_map iteration
	fallbackTechnique.clear();
	for (const auto& name : techniques | std::views::keys)
		if (std::ranges::find(FocusTechniques, name) == FocusTechniques.end() && (fallbackTechnique.empty() || name < fallbackTechnique))
			fallbackTechnique = name;

	return applied;
}

void ENBDepthOfField::Execute()
{
	auto& textureManager = TextureManager::GetSingleton();

	// FO4: the chain's scene copy stands where Skyrim read kMAIN.
	auto& textureMain = EffectManager::GetSingleton().textureOriginal;
	if (!textureMain.texture || !textureMain.srv)
		return RejectPass();

	auto* textureHDRTemp = textureManager.GetCommonTexture("TextureHDRTemp");
	auto* textureHDRTemp2 = textureManager.GetCommonTexture("TextureHDRTemp2");
	if (!textureHDRTemp || !textureHDRTemp2)
		return RejectPass();

	// Only advance the history pair on frames that run DOF
	const bool swap = swapHistory;

	auto& textureApertureRead = effectTextureCache[swap ? "TextureApertureSwap" : "TextureAperture"];
	auto& textureApertureWrite = effectTextureCache[swap ? "TextureAperture" : "TextureApertureSwap"];
	auto& textureReadFocus = effectTextureCache["TextureReadFocus"];
	auto& textureFocusRead = effectTextureCache[swap ? "TextureFocusSwap" : "TextureFocus"];
	auto& textureFocusWrite = effectTextureCache[swap ? "TextureFocus" : "TextureFocusSwap"];

	if (!textureApertureRead.srv || !textureApertureRead.rtv || !textureApertureWrite.rtv || !textureApertureWrite.srv ||
		!textureReadFocus.rtv || !textureReadFocus.srv ||
		!textureFocusRead.srv || !textureFocusRead.rtv || !textureFocusWrite.rtv || !textureFocusWrite.srv)
		return RejectPass();

	// The two helpers can be omitted independently
	static constexpr float clearColor[4] = {};
	if (!apertureValid)
		cs::engine::GetImmediateContext()->ClearRenderTargetView(textureApertureRead.rtv.get(), clearColor);
	if (!focusValid)
		cs::engine::GetImmediateContext()->ClearRenderTargetView(textureFocusRead.rtv.get(), clearColor);

	SetShaderResourceVariable("TexturePrevious", textureApertureRead.srv.get());
	apertureValid = ExecuteTechnique("Aperture", textureApertureWrite);
	apertureSRV = apertureValid ? textureApertureWrite.srv.get() : nullptr;
	// FO4: the engine frame counter replaces State::frameCount.
	apertureFrame = cs::engine::GetFrameCount();

	SetShaderResourceVariable("TextureAperture", apertureSRV);
	const bool readFocus = ExecuteTechnique("ReadFocus", textureReadFocus);

	SetShaderResourceVariable("TexturePrevious", textureFocusRead.srv.get());
	SetShaderResourceVariable("TextureCurrent", readFocus ? textureReadFocus.srv.get() : nullptr);
	focusValid = ExecuteTechnique("Focus", textureFocusWrite);

	SetShaderResourceVariable("TextureFocus", focusValid ? textureFocusWrite.srv.get() : nullptr);
	SetShaderResourceVariable("TextureOriginal", textureMain.srv.get());

	const auto technique = selectedTechniqueIndex < uiTechniques.size() ? GetSelectedTechnique() : fallbackTechnique;
	auto [executed, inOutput, inTemp] = ExecuteTechniqueSequence(technique, textureMain.srv.get(), *textureHDRTemp, *textureHDRTemp2);

	if (executed && (inOutput || inTemp)) {
		auto* result = inOutput ? textureHDRTemp : textureHDRTemp2;
		if (!EffectManager::GetSingleton().CopyToTarget(result->texture.get(), result->srv.get(), textureMain.texture.get(), textureMain.rtv.get()))
			return RejectPass();
	}

	swapHistory = !swapHistory;
}

void ENBDepthOfField::UpdateEffectVariables()
{
	auto& settingManager = SettingManager::GetSingleton();

	if (!idsCached) {
		idApertureTime = settingManager.GetSettingID("ApertureTime", "DEPTHOFFIELD");
		idFocusingTime = settingManager.GetSettingID("FocusingTime", "DEPTHOFFIELD");
		idEnableAdaptation = settingManager.GetSettingID("EnableAdaptation", "EFFECT");
		idsCached = true;
	}

	// DOF runs before adaptation and sees its last completed output
	auto& adaptation = EffectManager::GetSingleton().enbAdaptation;
	ID3D11ShaderResourceView* adaptationSRV = nullptr;
	if (idEnableAdaptation != 0xFFFFFFFF && settingManager.GetValue<bool>(idEnableAdaptation) && adaptation.IsCompiled())
		adaptationSRV = adaptation.GetOutputSRV();
	// FO4: with UseOriginalAdaptation the game's luminance texture stands for the preset's adaptation result.
	if (auto* gameAdaptation = EffectManager::GetSingleton().textureGameAdaptation)
		adaptationSRV = gameAdaptation;
	SetShaderResourceVariable("TextureAdaptation", adaptationSRV);

	// FO4: the frame time is the chain's own Timer.w, a wall-clock delta.
	const float deltaTime = EffectManager::GetSingleton().GetCommonData().timer[3];
	auto blendFactor = [&](uint32_t settingID) {
		const float time = settingManager.GetValue<float>(settingID);
		return std::clamp(time > 0.0f ? deltaTime / time : 1.0f, 0.0f, 1.0f);
	};

	float4 dofParameters{};
	dofParameters.z = apertureValid ? blendFactor(idApertureTime) : 1.0f;
	dofParameters.w = focusValid ? blendFactor(idFocusingTime) : 1.0f;

	SetVectorVariable("DofParameters", &dofParameters, sizeof(dofParameters));
}

ID3D11ShaderResourceView* ENBDepthOfField::GetApertureSRV() const
{
	return apertureFrame == cs::engine::GetFrameCount() ? apertureSRV : nullptr;
}

void ENBDepthOfField::CreateEffectTextures()
{
	effectTextureCache["TextureAperture"] = CreateTexture(1, 1, DXGI_FORMAT_R32_FLOAT, "ENBDepthOfField::TextureAperture");
	effectTextureCache["TextureApertureSwap"] = CreateTexture(1, 1, DXGI_FORMAT_R32_FLOAT, "ENBDepthOfField::TextureApertureSwap");
	effectTextureCache["TextureReadFocus"] = CreateTexture(16, 16, DXGI_FORMAT_R32_FLOAT, "ENBDepthOfField::TextureReadFocus");
	effectTextureCache["TextureFocus"] = CreateTexture(1, 1, DXGI_FORMAT_R32_FLOAT, "ENBDepthOfField::TextureFocus");
	effectTextureCache["TextureFocusSwap"] = CreateTexture(1, 1, DXGI_FORMAT_R32_FLOAT, "ENBDepthOfField::TextureFocusSwap");
}
