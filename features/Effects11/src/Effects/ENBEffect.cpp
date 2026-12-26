#include "ENBEffect.h"

#include "../EffectManager.h"
#include "../SettingManager.h"
#include "../TextureManager.h"

#include "RE/I/ImageSpaceManager.h"
#include "Render/RenderExtents.h"

static constexpr auto OriginalTechnique = "ORIGINALPOSTPROCESS";

static bool UseOriginalPostProcessing()
{
	return SettingManager::GetSingleton().GetValue<bool>("UseOriginalPostProcessing", "EFFECT");
}

// FO4: Fallout 4 presets keep this technique for UseOriginalPostProcessing, so it draws and the other stages still run, where Skyrim stops the chain.
std::string ENBEffect::GetImageTechnique() const
{
	return UseOriginalPostProcessing() && techniques.contains(OriginalTechnique) ? OriginalTechnique : GetSelectedTechnique();
}

uint32_t ENBEffect::GetImageTechniqueIndex() const
{
	if (!UseOriginalPostProcessing() || !techniques.contains(OriginalTechnique))
		return selectedTechniqueIndex;

	// The end index distinguishes an unlisted override from any selectable technique.
	const auto original = std::ranges::find(uiTechniques, OriginalTechnique, &UITechnique::techniqueName);
	return static_cast<uint32_t>(original - uiTechniques.begin());
}

bool ENBEffect::LeavesFrameToGame() const
{
	return UseOriginalPostProcessing() && !techniques.contains(OriginalTechnique);
}

void ENBEffect::Execute()
{
	wroteImage = false;
	auto& textureManager = TextureManager::GetSingleton();

	auto textureSDRTemp = textureManager.GetCommonTexture("TextureSDRTemp");
	auto textureSDRTemp2 = textureManager.GetCommonTexture("TextureSDRTemp2");

	if (!textureSDRTemp || !textureSDRTemp2) {
		return;
	}

	// FO4: the chain's scene copy stands where Skyrim read kMAIN.
	auto& textureOriginal = EffectManager::GetSingleton().textureOriginal;

	if (!textureOriginal.srv) {
		return;
	}

	// Execute with: input (16bit HDR), output (10bit SDR), temp (10bit SDR)
	[[maybe_unused]] auto [executed, inOutput, inTemp] = ExecuteTechniqueSequence(GetImageTechnique(), textureOriginal.srv.get(), *textureSDRTemp, *textureSDRTemp2);

	if (executed && !inOutput)
		textureManager.SwapTextures("TextureSDRTemp", "TextureSDRTemp2");
	wroteImage = executed;
}

void ENBEffect::UpdateEffectVariables()
{
	// FO4: Fallout 4 presets read Params01 in the layout of the game's ISHDR constants.
	// Rows 1, 2, 4 and 6 are neutral until image-space data exists. Row 4 is the bloom UV scale: 1 for the preset's own bloom,
	// which fills its 1024 target, and the render ratio for the game's bloom under UseOriginalBloom (OG presets read zw, NG
	// and AE read xy). Row 5 stays zero because the game's shader applies the fade after the preset, which reads the amount
	// from FO4FadeAmount.
	float4 rows[7]{ {}, { 1, 1, 1, 0 }, { 1, 0, 1, 1 }, {}, { 1, 1, 1, 1 }, {}, { 1, 1, 1, 1 } };
	float FO4FadeAmount = 0.0f;

	auto& effectManager = EffectManager::GetSingleton();
	if (effectManager.textureGameBloom) {
		const auto resolution = cs::render::GetRenderResolution();
		rows[4] = { resolution.widthRatio, resolution.heightRatio, resolution.widthRatio, resolution.heightRatio };
	}

	if (auto imageSpaceManager = RE::ImageSpaceManager::GetSingleton()) {
		auto& data = imageSpaceManager->currentEOFData;
		auto& baseData = data.baseData;

		rows[1] = { baseData.hdrData.autoExposureMax,
			baseData.hdrData.autoExposureMin,
			baseData.hdrData.middleGray,
			baseData.hdrData.tonemapE };

		rows[2].x = baseData.cinematicData.saturation;
		rows[2].z = baseData.cinematicData.contrast;
		rows[2].w = baseData.cinematicData.brightness;

		rows[3] = { baseData.tintData.color.red,
			baseData.tintData.color.green,
			baseData.tintData.color.blue,
			baseData.tintData.amount };

		rows[6] = { baseData.hdrData.bloomThreshold, baseData.hdrData.bloomScale, 1, 1 };

		FO4FadeAmount = data.modData.fadeAmount;
	}

	// FO4: only the rows the preset declares are written.
	if (auto* params01 = GetCachedVariable("Params01"); params01 && params01->IsValid()) {
		D3DX11_EFFECT_TYPE_DESC type{};
		if (SUCCEEDED(params01->GetType()->GetDesc(&type)) && type.Type == D3D_SVT_FLOAT && type.Columns == 4 && type.Rows == 1 && type.Elements)
			params01->SetRawValue(rows, 0, std::min(type.Elements, 7u) * sizeof(float4));
	}

	SetVectorVariable("FO4FadeAmount", &FO4FadeAmount, sizeof(FO4FadeAmount));

	auto& textureManager = TextureManager::GetSingleton();
	auto& settingManager = SettingManager::GetSingleton();

	if (!idsCached) {
		idBloomAmount = settingManager.GetSettingID("Amount", "BLOOM");
		idLensAmount = settingManager.GetSettingID("Amount", "LENS");
		idEnableBloom = settingManager.GetSettingID("EnableBloom", "EFFECT");
		idEnableLens = settingManager.GetSettingID("EnableLens", "EFFECT");
		idEnableAdaptation = settingManager.GetSettingID("EnableAdaptation", "EFFECT");
		idsCached = true;
	}

	float4 enbParams01{};
	enbParams01.x = settingManager.GetInterpolatedTimeOfDayValue("Amount", "BLOOM");
	enbParams01.y = settingManager.GetInterpolatedTimeOfDayValue("Amount", "LENS");

	SetVectorVariable("ENBParams01", &enbParams01, sizeof(enbParams01));

	auto bindTextureIfEnabled = [&](uint32_t settingID, const char* shaderVar, const char* textureName) {
		ID3D11ShaderResourceView* srv = nullptr;
		if (settingID != 0xFFFFFFFF && settingManager.GetValue<bool>(settingID)) {
			auto* texture = textureManager.FindCommonTexture(textureName);
			srv = texture ? texture->srv.get() : nullptr;
		}
		SetShaderResourceVariable(shaderVar, srv);
	};

	bindTextureIfEnabled(effectManager.enbBloom.IsCompiled() && effectManager.enbBloom.HasOutput() ? idEnableBloom : 0xFFFFFFFF, "TextureBloom", "TextureBloom");
	bindTextureIfEnabled(effectManager.enbLens.IsCompiled() && effectManager.enbLens.HasOutput() ? idEnableLens : 0xFFFFFFFF, "TextureLens", "TextureLens");

	const bool useAdaptation = idEnableAdaptation != 0xFFFFFFFF && settingManager.GetValue<bool>(idEnableAdaptation) && effectManager.enbAdaptation.IsCompiled();
	SetShaderResourceVariable("TextureAdaptation", useAdaptation ? effectManager.enbAdaptation.GetOutputSRV() : nullptr);

	// FO4: with UseOriginalBloom or UseOriginalAdaptation the preset reads the game's own bloom and luminance, whatever its Enable keys say.
	if (effectManager.textureGameBloom)
		SetShaderResourceVariable("TextureBloom", effectManager.textureGameBloom);
	if (effectManager.textureGameAdaptation)
		SetShaderResourceVariable("TextureAdaptation", effectManager.textureGameAdaptation);

	SetShaderResourceVariable("TextureOriginal", effectManager.textureOriginal.srv.get());
}