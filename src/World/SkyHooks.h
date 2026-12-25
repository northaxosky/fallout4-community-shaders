#pragma once

#include "Render/RenderHooks.h"

namespace RE
{
	class Sky;
}

namespace cs::engine
{
	using SkyUpdateColorsCallback = void (*)(RE::Sky*);

	// Runs after Sky::UpdateColors blended the weather colors, before the clouds update.
	// Register in Load/OnPostPostLoad; a job worker can run the callbacks while the render thread draws.
	bool RegisterPostSkyUpdateColors(Feature& a_owner, SkyUpdateColorsCallback a_callback, HookPriority a_priority = HookPriority::Default);
}
