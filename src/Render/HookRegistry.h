#pragma once

#include "Log.h"
#include "Render/EngineCallSite.h"
#include "Render/RenderHooks.h"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cs::engine
{
	// Entries run in priority order; equal priorities keep registration order.
	template <class Entry>
	void InsertByPriority(std::vector<Entry>& a_entries, Entry a_entry)
	{
		a_entries.push_back(std::move(a_entry));
		std::ranges::stable_sort(a_entries, {}, [](const Entry& a_item) { return static_cast<int>(a_item.priority); });
	}

	struct HookInstall
	{
		std::string name;
		bool installed = false;
		std::string detail;
		// Telemetry-only hooks may fail without failing the capture.
		bool required = true;
	};

	// Redirects a verified call site through a_install (stl::write_thunk_call).
	[[nodiscard]] inline HookInstall InstallCallSiteHook(const CallSiteAnchor& a_anchor, void (*a_install)(std::uintptr_t))
	{
		HookInstall install{ .name = std::string(a_anchor.name) };
		const auto site = ResolveCallSite(a_anchor);
		if (!site) {
			install.detail = site.error();
			return install;
		}
		a_install(*site);
		install.installed = true;
		install.detail = std::format("call site {:#x}", *site);
		return install;
	}

	// Reports a hook by the original address it captured.
	template <class Hook>
	[[nodiscard]] HookInstall ReportHookInstall(std::string_view a_name)
	{
		const auto original = Hook::func.address();
		return { .name = std::string(a_name), .installed = original != 0, .detail = original ? std::format("original {:#x}", original) : "unresolved" };
	}

	template <class Hook>
	[[nodiscard]] HookInstall InstallDetourHook(REL::VariantID a_id, std::string_view a_name)
	{
		stl::detour_thunk<Hook>(a_id);
		return ReportHookInstall<Hook>(a_name);
	}

	// Detours a_id once; false, and logged, if the hook did not attach.
	template <class Hook>
	bool EnsureDetourInstalled(bool& a_installed, REL::VariantID a_id, const char* a_name)
	{
		if (a_installed) {
			return true;
		}
		auto* log = cs::log::Get("cs.hooks");
		if (!InstallDetourHook<Hook>(a_id, a_name).installed) {
			log->error("Hook failed on {}", a_name);
			return false;
		}
		a_installed = true;
		log->info("Hook installed on {}", a_name);
		return true;
	}
}
