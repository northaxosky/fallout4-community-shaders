#pragma once

#include "Render/RenderHooks.h"

#include "RE/N/NVGodrays.h"

namespace RE
{
	class Sky;
	class Setting;
}

namespace cs::engine
{
	using SkyUpdateColorsCallback = void (*)(RE::Sky*);
	// One owner can move the directional flash to ambient after the colour pass.
	using SkyFlashSetting = RE::Setting* (*)(RE::Sky*);

	// Runs after Sky::UpdateColors blended the weather colors, before the clouds update.
	// Register in Load/OnPostPostLoad; a job worker can run the callbacks while the render thread draws.
	bool RegisterPostSkyUpdateColors(Feature& a_owner, SkyUpdateColorsCallback a_callback, HookPriority a_priority = HookPriority::Default, SkyFlashSetting a_flash = nullptr);

	// Keep the weather rebuild and preset grade on the same engine result, in priority order.
	using GodraySettingsCallback = void (*)(RE::Sky*, RE::NVGodrays::MediumSettings&, RE::NVGodrays::PostprocessSettings&);
	bool RegisterPostGodraySettings(Feature& a_owner, GodraySettingsCallback a_callback, HookPriority a_priority = HookPriority::Default);
}
