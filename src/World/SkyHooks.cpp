#include "World/SkyHooks.h"

#include "Render/HookRegistry.h"
#include "Render/RuntimeCallback.h"

#include "RE/S/Sky.h"

#include <vector>

namespace cs::engine
{
	namespace
	{
		struct Entry
		{
			HookPriority priority;
			SkyUpdateColorsCallback callback;
			Feature* owner;
		};

		std::vector<Entry> g_postUpdateColors;
		bool g_updateColorsInstalled = false;

		struct Sky_UpdateColors
		{
			static void thunk(RE::Sky* a_sky)
			{
				func(a_sky);
				for (const auto& entry : g_postUpdateColors)
					render::RunRenderCallback(entry.owner, "PostSkyUpdateColors", [&] { entry.callback(a_sky); });
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	bool RegisterPostSkyUpdateColors(Feature& a_owner, SkyUpdateColorsCallback a_callback, HookPriority a_priority)
	{
		if (!RenderHookRegistrationAllowed("PostSkyUpdateColors") ||
			!EnsureDetourInstalled<Sky_UpdateColors>(g_updateColorsInstalled, RE::ID::Sky::UpdateColors, "Sky::UpdateColors"))
			return false;
		InsertByPriority(g_postUpdateColors, Entry{ a_priority, a_callback, &a_owner });
		return true;
	}
}
