#pragma once

#include "ExtendedEffect.h"

namespace cs::render
{
	struct ENBSettings;
}

class ENBAdaptation : public EffectBase
{
public:
	virtual std::string GetName() const override { return "enbadaptation.fx"; }

	virtual void Execute() override;
	virtual void UpdateEffectVariables() override;
	void Unload() override;

	// FO4: the frame upload supplies the disk radius. Only a matching replacement draw confirms it.
	void SetSunMask(uint32_t a_frame, const cs::render::ENBSettings& a_settings) noexcept;
	void ConfirmSunMask(uint32_t a_frame) noexcept;
	void ClearSunMask() noexcept;

	/** @brief The adaptation texture the latest Execute wrote, or nullptr if it did not write one. */
	ID3D11ShaderResourceView* GetOutputSRV() const;

	// FO4: the chain starts the exposure history again after a resize, a game reset or a skipped frame.
	/** @brief Makes the next Execute start from a neutral exposure and take the measured value at once. */
	void ResetHistory() { outputTextureName = nullptr; }

	TextureManager::Texture textureCurrent;

protected:
	void CreateEffectTextures() override;

private:
	/** @brief Names of the adaptation ping-pong pair for this frame: (previous, output). */
	std::pair<const char*, const char*> GetTextureNames() const;

	bool EnsureSunMaskResources();
	ID3D11ShaderResourceView* MaskProceduralSun(ID3D11ShaderResourceView* a_source);

	struct SunMask
	{
		uint32_t frame = 0;
		float diskCos = 0.0f;
		bool confirmed = false;
	} sunMask;
	TextureManager::Texture textureSunMasked;
	winrt::com_ptr<ID3D11PixelShader> sunMaskPS;
	winrt::com_ptr<ID3D11Buffer> sunMaskCB;
	winrt::com_ptr<ID3D11SamplerState> sunMaskSampler;
	bool sunMaskFailed = false;

	const char* outputTextureName = nullptr;  // literal from GetTextureNames

	uint32_t idForceMinMax = 0xFFFFFFFF;
	uint32_t idAdaptTime = 0xFFFFFFFF;
	uint32_t idAdaptMin = 0xFFFFFFFF;
	uint32_t idAdaptMax = 0xFFFFFFFF;
	uint32_t idAdaptSens = 0xFFFFFFFF;
	bool idsCached = false;
};
