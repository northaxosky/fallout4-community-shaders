#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cs::engine
{
	using RuntimeOffsets = std::array<std::ptrdiff_t, 3>;

	// A call inside an engine function, per runtime, and what it must call.
	template <class Target>
	struct SiteAnchor
	{
		std::string_view name;
		REL::VariantID function;
		RuntimeOffsets offset{};
		Target target;
	};

	// Rel32 call to an engine function.
	using CallSiteAnchor = SiteAnchor<REL::VariantID>;

	// COM vtable call on the context; offset is the vtable byte offset.
	struct ContextVtableCall
	{
		std::uint8_t offset = 0;
	};
	using ContextCallSiteAnchor = SiteAnchor<ContextVtableCall>;

	// The call itself, call [r10+disp32], with the vtable pointer already loaded.
	struct ContextIndirectCall
	{
		std::uint16_t offset = 0;
	};
	using ContextIndirectCallSiteAnchor = SiteAnchor<ContextIndirectCall>;

	// A tail call, jmp [rax+disp32], with the context vtable already loaded.
	struct ContextTailJump
	{
		std::uint16_t offset = 0;
	};
	using ContextTailJumpSiteAnchor = SiteAnchor<ContextTailJump>;

	// Bytes each runtime holds at the site before a patch overwrites them.
	struct ExpectedBytes
	{
		std::array<std::span<const std::uint8_t>, 3> runtime;
	};
	using PatchSiteAnchor = SiteAnchor<ExpectedBytes>;

	// Returns the site once it calls the anchor's target or a foreign hook.
	[[nodiscard]] std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const CallSiteAnchor& a_anchor) noexcept;
	// Sites of one thunk share its saved original, so they must share a target.
	[[nodiscard]] std::expected<std::vector<std::uintptr_t>, std::string> ResolveSharedCallSites(
		std::span<const CallSiteAnchor> a_anchors);
	[[nodiscard]] std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const ContextCallSiteAnchor& a_anchor) noexcept;
	[[nodiscard]] std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const ContextIndirectCallSiteAnchor& a_anchor) noexcept;
	[[nodiscard]] std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const ContextTailJumpSiteAnchor& a_anchor) noexcept;

	// Resolve all sites first so the group installs whole or not at all.
	template <class Hook>
	[[nodiscard]] std::expected<void, std::string> InstallCallSites(
		std::span<const CallSiteAnchor> a_anchors)
	{
		auto sites = ResolveSharedCallSites(a_anchors);
		if (!sites)
			return std::unexpected(std::move(sites.error()));
		for (const auto site : *sites)
			stl::write_thunk_call<Hook>(site);
		return {};
	}

	// Resolves every projected anchor, or returns the first error.
	template <class Items, class Projection = std::identity>
	[[nodiscard]] std::expected<std::vector<std::uintptr_t>, std::string> ResolveAll(
		const Items& a_items,
		Projection a_projection = {})
	{
		std::vector<std::uintptr_t> sites;
		sites.reserve(a_items.size());
		for (const auto& item : a_items) {
			auto site = ResolveCallSite(std::invoke(a_projection, item));
			if (!site)
				return std::unexpected(std::move(site.error()));
			sites.push_back(*site);
		}
		return sites;
	}

	// One site per hook; all resolve before any is patched.
	template <class... Hooks>
	[[nodiscard]] std::expected<void, std::string> InstallCallSiteHooks(
		const std::array<CallSiteAnchor, sizeof...(Hooks)>& a_anchors)
	{
		const auto sites = ResolveAll(a_anchors);
		if (!sites)
			return std::unexpected(sites.error());
		[&]<std::size_t... I>(std::index_sequence<I...>) {
			(stl::write_thunk_call<Hooks>((*sites)[I]), ...);
		}(std::index_sequence_for<Hooks...>{});
		return {};
	}

	// Verifies the write and restores the original bytes on mismatch.
	[[nodiscard]] std::expected<void, std::string> WriteVerifiedPatch(
		std::uintptr_t a_site,
		std::span<const std::uint8_t> a_patch) noexcept;

	// Verifies every site, then writes a_patch over each; all or none.
	[[nodiscard]] std::expected<void, std::string> WritePatchGroup(
		std::span<const PatchSiteAnchor> a_sites,
		std::span<const std::uint8_t> a_patch) noexcept;

	// Overwrites SiteLength bytes at a_site with a_branch padded by NOPs.
	template <std::size_t SiteLength, class Branch>
	[[nodiscard]] std::expected<std::array<std::uint8_t, SiteLength>, std::string> WriteBranchPatch(
		std::uintptr_t a_site,
		const Branch& a_branch) noexcept
	{
		static_assert(sizeof(Branch) <= SiteLength);
		std::array<std::uint8_t, SiteLength> patch;
		patch.fill(REL::NOP);
		std::memcpy(patch.data(), std::addressof(a_branch), sizeof(Branch));
		if (auto written = WriteVerifiedPatch(a_site, patch); !written)
			return std::unexpected(std::move(written.error()));
		return patch;
	}

	// Replaces a resolved context call with a call to a same-signature thunk.
	[[nodiscard]] std::expected<void, std::string> RedirectContextCall(
		std::uintptr_t a_site,
		std::uintptr_t a_thunk) noexcept;
	// A context call and the same-signature function that replaces it.
	struct ContextCallRedirect
	{
		ContextCallSiteAnchor anchor;
		std::uintptr_t thunk = 0;
	};

	// Resolves every site before redirecting any.
	[[nodiscard]] std::expected<void, std::string> RedirectContextCalls(
		std::span<const ContextCallRedirect> a_redirects);
	// Same for a site resolved from a ContextIndirectCallSiteAnchor.
	[[nodiscard]] std::expected<void, std::string> RedirectContextIndirectCall(
		std::uintptr_t a_site,
		std::uintptr_t a_thunk) noexcept;
}