#pragma once

#include "ExtendedEffect.h"

class ENBLens : public EffectBase
{
public:
	virtual std::string GetName() const override { return "enblens.fx"; }

	virtual void Execute() override;

	virtual void UpdateEffectVariables() override;
	bool SupportsNoTechnique() const override { return true; }
	bool IsDisabled() const { return !uiTechniques.empty() && selectedTechniqueIndex == 0; }
	bool HasOutput() const { return hasOutput && !IsDisabled(); }

private:
	bool hasOutput = false;
};