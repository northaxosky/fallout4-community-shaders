#pragma once

#include "ExtendedEffect.h"

class ENBDepthOfField : public EffectBase
{
public:
	virtual std::string GetName() const override { return "enbdepthoffield.fx"; }

	/** @brief Loads the effect, resets focus history and caches the image technique used when no UIName technique exists. */
	virtual bool Apply() override;
	virtual void Execute() override;
	virtual void UpdateEffectVariables() override;

	/** @brief This frame's aperture texture for other effects, or null if DOF did not run this frame. */
	ID3D11ShaderResourceView* GetApertureSRV() const;

	// FO4: the chain starts the focus history again after a resize, a game reset or a skipped frame, and asks which technique draws the image to see whether it reads depth.
	/** @brief Makes the next frame clear the aperture and focus histories and skip their blending, and drops the published aperture. */
	void ResetHistory()
	{
		apertureValid = false;
		focusValid = false;
		apertureSRV = nullptr;
	}
	/** @brief The technique Execute draws the image with: the selected one, or the fallback when no UIName technique exists. */
	std::string GetImageTechnique() const { return selectedTechniqueIndex < uiTechniques.size() ? GetSelectedTechnique() : fallbackTechnique; }

protected:
	void CreateEffectTextures() override;

private:
	uint32_t idApertureTime = 0xFFFFFFFF;
	uint32_t idFocusingTime = 0xFFFFFFFF;
	uint32_t idEnableAdaptation = 0xFFFFFFFF;
	bool idsCached = false;
	bool apertureValid = false;
	bool focusValid = false;
	std::string fallbackTechnique;

	ID3D11ShaderResourceView* apertureSRV = nullptr;
	uint32_t apertureFrame = UINT32_MAX;
	bool swapHistory = false;
};
