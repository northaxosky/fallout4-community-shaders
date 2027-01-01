#include "World/SkyHooks.h"

#include "Render/HookRegistry.h"
#include "Render/RuntimeCallback.h"

#include "RE/S/Setting.h"
#include "RE/S/Sky.h"

#include <vector>

namespace cs::engine
{
	namespace
	{
		template <class Callback>
		struct Entry
		{
			HookPriority priority;
			Callback callback;
			Feature* owner;
		};

		std::vector<Entry<SkyUpdateColorsCallback>> g_postUpdateColors;
		Entry<SkyFlashSetting> g_flash{};
		std::vector<Entry<GodraySettingsCallback>> g_postGodraySettings;
		bool g_godraysInstalled = false;
		bool g_updateColorsInstalled = false;

		struct Sky_GetGodraysSettings
		{
			static void thunk(RE::Sky* a_sky, RE::NVGodrays::MediumSettings* a_medium, RE::NVGodrays::PostprocessSettings* a_postprocess)
			{
				func(a_sky, a_medium, a_postprocess);
				if (!a_sky || !a_medium || !a_postprocess)
					return;
				for (const auto& entry : g_postGodraySettings)
					render::RunRenderCallback(entry.owner, "PostGodraySettings", [&] { entry.callback(a_sky, *a_medium, *a_postprocess); });
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Sky_UpdateColors
		{
			static void thunk(RE::Sky* a_sky)
			{
				RE::Setting* flash = nullptr;
				if (g_flash.callback)
					render::RunRenderCallback(g_flash.owner, "SkyFlashSetting", [&] { flash = g_flash.callback(a_sky); });
				if (flash) {
					const float scale = flash->GetFloat();
					flash->SetFloat(0.0f);
					func(a_sky);
					flash->SetFloat(scale);
				} else {
					func(a_sky);
				}
				for (const auto& entry : g_postUpdateColors)
					render::RunRenderCallback(entry.owner, "PostSkyUpdateColors", [&] { entry.callback(a_sky); });
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	bool RegisterPostSkyUpdateColors(Feature& a_owner, SkyUpdateColorsCallback a_callback, HookPriority a_priority, SkyFlashSetting a_flash)
	{
		if ((a_flash && g_flash.callback) || !RenderHookRegistrationAllowed("PostSkyUpdateColors") ||
			!EnsureDetourInstalled<Sky_UpdateColors>(g_updateColorsInstalled, RE::ID::Sky::UpdateColors, "Sky::UpdateColors"))
			return false;
		InsertByPriority(g_postUpdateColors, Entry{ a_priority, a_callback, &a_owner });
		if (a_flash)
			g_flash = { a_priority, a_flash, &a_owner };
		return true;
	}

	bool RegisterPostGodraySettings(Feature& a_owner, GodraySettingsCallback a_callback, HookPriority a_priority)
	{
		if (!RenderHookRegistrationAllowed("PostGodraySettings") ||
			!EnsureDetourInstalled<Sky_GetGodraysSettings>(g_godraysInstalled, RE::ID::Sky::GetGodraysSettings, "Sky::GetGodraysSettings"))
			return false;
		InsertByPriority(g_postGodraySettings, Entry{ a_priority, a_callback, &a_owner });
		return true;
	}
}
