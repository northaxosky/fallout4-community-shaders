#pragma once

#include "ExtendedEffect.h"

// FO4: Fallout 4 presets ship enbeffectprepass.fx, an HDR stage that runs before depth of field; Skyrim presets have none.
class ENBEffectPrePass : public EffectBase
{
public:
	virtual std::string GetName() const override { return "enbeffectprepass.fx"; }

	virtual void Execute() override;
	virtual void UpdateEffectVariables() override;
};
