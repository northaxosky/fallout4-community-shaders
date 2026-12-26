#pragma once

#include "ExtendedEffect.h"

class ENBEffect : public EffectBase
{
public:
	virtual std::string GetName() const override { return "enbeffect.fx"; }
	virtual bool IsRequired() const override { return true; }

	virtual void Execute() override;
	bool WroteImage() const noexcept { return wroteImage; }

	virtual void UpdateEffectVariables() override;

	/** @brief The technique that draws the image; UseOriginalPostProcessing changes it without touching the selection. */
	std::string GetImageTechnique() const;
	/** @brief Index for history tracking, including an original technique hidden from the menu. */
	uint32_t GetImageTechniqueIndex() const;
	/** @brief True when UseOriginalPostProcessing is on and the preset has no technique for it, so the game draws the frame. */
	bool LeavesFrameToGame() const;

private:
	bool wroteImage = false;
	uint32_t idBloomAmount = 0xFFFFFFFF;
	uint32_t idLensAmount = 0xFFFFFFFF;
	uint32_t idEnableBloom = 0xFFFFFFFF;
	uint32_t idEnableLens = 0xFFFFFFFF;
	uint32_t idEnableAdaptation = 0xFFFFFFFF;
	bool idsCached = false;
};