#pragma once

#include "Render/PresetLighting.h"

class SettingManager;

namespace E11Lighting
{
	void Register(SettingManager& a_settings);
	cs::render::PresetLighting Resolve(SettingManager& a_settings, bool a_interior);
}
