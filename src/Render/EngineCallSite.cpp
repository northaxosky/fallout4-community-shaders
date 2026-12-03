#include "Render/EngineCallSite.h"

#include "PCH.h"

#include "Log.h"
#include "Utils/HookOwner.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>
#include <vector>

namespace cs::engine
{
	namespace
	{
		enum class CallSiteKind : std::uint8_t
		{
			kExpected,
			kNotACall,
			kWrongTarget
		};

		struct CallSiteClassification
		{
			CallSiteKind kind = CallSiteKind::kNotACall;
			std::uintptr_t target = 0;
		};

		[[nodiscard]] constexpr CallSiteClassification ClassifyCallSite(
			std::span<const std::uint8_t, 5> a_bytes,
			std::uintptr_t a_site,
			std::uintptr_t a_expectedTarget) noexcept
		{
			if (a_bytes[0] != 0xE8)
				return {};
			const auto displacement = static_cast<std::int32_t>(
				static_cast<std::uint32_t>(a_bytes[1]) |
				(static_cast<std::uint32_t>(a_bytes[2]) << 8) |
				(static_cast<std::uint32_t>(a_bytes[3]) << 16) |
				(static_cast<std::uint32_t>(a_bytes[4]) << 24));
			const auto target = a_site + 5 + static_cast<std::intptr_t>(displacement);
			return { target == a_expectedTarget ? CallSiteKind::kExpected : CallSiteKind::kWrongTarget, target };
		}

		// COM call on the object in rcx: mov rax,[rcx]; call [rax+disp8].
		[[nodiscard]] constexpr bool IsContextVirtualCall(
			std::span<const std::uint8_t, 6> a_bytes,
			std::uint8_t a_vtableOffset) noexcept
		{
			return a_bytes[0] == 0x48 && a_bytes[1] == 0x8B && a_bytes[2] == 0x01 &&
			       a_bytes[3] == 0xFF && a_bytes[4] == 0x50 && a_bytes[5] == a_vtableOffset;
		}

		constexpr std::size_t kIndirectCallLength = 7;

		// A 3-byte opcode then disp32, the vtable offset.
		struct Disp32Indirect
		{
			std::array<std::uint8_t, 3> opcode;
			std::string_view mnemonic;
		};
		// call qword ptr [r10+disp32]: 41 FF 92 <disp32>.
		constexpr Disp32Indirect kR10IndirectCall{ { 0x41, 0xFF, 0x92 }, "call [r10" };
		// jmp qword ptr [rax+disp32]: 48 FF A0 <disp32>; [r10+disp32]: 49 FF A2.
		constexpr std::array<Disp32Indirect, 2> kTailJumps{ {
			{ { 0x48, 0xFF, 0xA0 }, "jmp [rax" },
			{ { 0x49, 0xFF, 0xA2 }, "jmp [r10" },
		} };

		template <class Branch, std::size_t SiteLength>
		std::expected<void, std::string> RedirectBranch(
			std::uintptr_t a_site,
			std::uintptr_t a_thunk,
			std::string_view a_kind) noexcept
		{
			try {
				auto& trampoline = REL::GetTrampoline();
				// Trampoline exhaustion is fatal inside CommonLib, so refuse first.
				if (trampoline.free_size() < sizeof(REL::ASM::JMP14))
					return std::unexpected(std::format("context {} redirect at {:#x}: trampoline is full", a_kind, a_site));
				const Branch branch(a_site, trampoline.allocate_branch5(a_thunk));
				static_assert(sizeof(Branch) <= SiteLength);
				std::array<std::uint8_t, SiteLength> patch;
				patch.fill(REL::NOP);
				std::memcpy(patch.data(), &branch, sizeof(Branch));
				if (const auto patched = WriteVerifiedPatch(a_site, patch); !patched)
					return std::unexpected(std::format("context {} redirect: {}", a_kind, patched.error()));
			} catch (const std::exception& e) {
				return std::unexpected(std::format("context {} redirect at {:#x}: {}", a_kind, a_site, e.what()));
			}
			return {};
		}

		std::string RuntimeLabel()
		{
			return std::format(
				"Fallout 4 {}", REX::FModule::GetExecutingModule().GetFileVersion());
		}

		bool InsideText(std::uintptr_t a_site, std::size_t a_size) noexcept
		{
			const auto text = REX::FModule::GetExecutingModule().GetSection(".text");
			const auto begin = text.GetAddress();
			return a_site >= begin && a_site + a_size <= begin + text.GetSize();
		}

		std::uintptr_t RuntimeSite(const REL::VariantID& a_function, const RuntimeOffsets& a_offset)
		{
			return a_function.address() +
			       a_offset[static_cast<std::size_t>(REX::FModule::GetRuntimeIndex())];
		}

		template <std::size_t N>
		struct SiteBytes
		{
			std::uintptr_t site;
			std::array<std::uint8_t, N> bytes;
		};

		template <std::size_t N, class Target>
		std::expected<SiteBytes<N>, std::string> ReadSite(const SiteAnchor<Target>& a_anchor) noexcept
		{
			SiteBytes<N> read{ RuntimeSite(a_anchor.function, a_anchor.offset), {} };
			if (!InsideText(read.site, N)) {
				return std::unexpected(std::format(
					"{}: call site {:#x} is outside the {} executable code",
					a_anchor.name, read.site, RuntimeLabel()));
			}
			std::memcpy(read.bytes.data(), reinterpret_cast<const void*>(read.site), N);
			return read;
		}

		template <class Target>
		std::expected<std::uintptr_t, std::string> ResolveDisp32Site(
			const SiteAnchor<Target>& a_anchor,
			const Disp32Indirect& a_form) noexcept
		{
			const auto read = ReadSite<kIndirectCallLength>(a_anchor);
			if (!read)
				return std::unexpected(read.error());
			const auto& [site, bytes] = *read;
			const auto offset = a_anchor.target.offset;
			if (!std::ranges::equal(std::span(bytes).first<3>(), a_form.opcode) ||
				bytes[3] != (offset & 0xFF) || bytes[4] != (offset >> 8) || bytes[5] != 0 || bytes[6] != 0) {
				return std::unexpected(std::format(
					"{}: {} has no {}+{:#x}] at {:#x} (bytes {:02X} {:02X} {:02X} {:02X} {:02X} {:02X} {:02X})",
					a_anchor.name, RuntimeLabel(), a_form.mnemonic, offset, site,
					bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6]));
			}
			return site;
		}
	}

	std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const CallSiteAnchor& a_anchor) noexcept
	{
		const auto read = ReadSite<5>(a_anchor);
		if (!read)
			return std::unexpected(read.error());
		const auto [site, bytes] = *read;
		const auto expected = a_anchor.target.address();
		const auto classification = ClassifyCallSite(bytes, site, expected);
		switch (classification.kind) {
		case CallSiteKind::kExpected:
			return site;
		case CallSiteKind::kNotACall:
			return std::unexpected(std::format(
				"{}: {} has no rel32 call at {:#x} (bytes {:02X} {:02X} {:02X} {:02X} {:02X})",
				a_anchor.name, RuntimeLabel(), site,
				bytes[0], bytes[1], bytes[2], bytes[3], bytes[4]));
		case CallSiteKind::kWrongTarget:
			// A thunk call keeps the old target as its original, so it chains.
			if (!InsideText(classification.target, 1) &&
				cs::util::WarnIfForeignHook(a_anchor.name, classification.target))
				return site;
			return std::unexpected(std::format(
				"{}: {} call at {:#x} targets {:#x}, expected {:#x}",
				a_anchor.name, RuntimeLabel(), site, classification.target, expected));
		}
		std::unreachable();
	}

	std::expected<std::vector<std::uintptr_t>, std::string> ResolveSharedCallSites(
		std::span<const CallSiteAnchor> a_anchors)
	{
		auto resolved = ResolveAll(a_anchors);
		if (!resolved)
			return resolved;
		const auto& sites = *resolved;
		const auto target = &REL::ASM::CALL5::TARGET;
		for (std::size_t i = 1; i < sites.size(); ++i) {
			if (target(sites[i]) != target(sites[0])) {
				return std::unexpected(std::format(
					"{}: call at {:#x} targets {:#x}, but {} targets {:#x}; one hook cannot chain both",
					a_anchors[i].name, sites[i], target(sites[i]), a_anchors[0].name, target(sites[0])));
			}
		}
		return resolved;
	}

	std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const ContextCallSiteAnchor& a_anchor) noexcept
	{
		const auto read = ReadSite<6>(a_anchor);
		if (!read)
			return std::unexpected(read.error());
		const auto& [site, bytes] = *read;
		if (!IsContextVirtualCall(bytes, a_anchor.target.offset)) {
			return std::unexpected(std::format(
				"{}: {} has no context call [rax+{:#x}] at {:#x} (bytes {:02X} {:02X} {:02X} {:02X} {:02X} {:02X})",
				a_anchor.name, RuntimeLabel(), a_anchor.target.offset, site,
				bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]));
		}
		return site;
	}

	std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const ContextIndirectCallSiteAnchor& a_anchor) noexcept
	{
		return ResolveDisp32Site(a_anchor, kR10IndirectCall);
	}

	std::expected<std::uintptr_t, std::string> ResolveCallSite(
		const ContextTailJumpSiteAnchor& a_anchor) noexcept
	{
		return ResolveDisp32Site(a_anchor, kTailJumps[std::to_underlying(a_anchor.target.base)]);
	}

	std::expected<void, std::string> WriteVerifiedPatch(
		std::uintptr_t a_site,
		std::span<const std::uint8_t> a_patch) noexcept
	{
		const auto* site = reinterpret_cast<const void*>(a_site);
		const std::vector<std::uint8_t> original(
			static_cast<const std::uint8_t*>(site),
			static_cast<const std::uint8_t*>(site) + a_patch.size());
		const bool protectionRestored = REL::WriteSafe(a_site, a_patch.data(), a_patch.size());
		if (std::memcmp(site, a_patch.data(), a_patch.size()) != 0) {
			const bool restored = REL::WriteSafe(a_site, original.data(), original.size()) &&
			                      std::memcmp(site, original.data(), original.size()) == 0;
			if (!restored) {
				cs::log::Get("cs.render.enginecallsite")->error("patch at {:#x} could not be verified (rollback=false)", a_site);
				std::terminate();
			}
			FlushInstructionCache(GetCurrentProcess(), site, a_patch.size());
			return std::unexpected(std::format(
				"patch at {:#x} could not be verified (original restored)", a_site));
		}
		FlushInstructionCache(GetCurrentProcess(), site, a_patch.size());
		if (!protectionRestored) {
			cs::log::Get("cs.render.enginecallsite")
				->warn("patch at {:#x} is live but its page protection was not restored", a_site);
		}
		return {};
	}

	std::expected<void, std::string> WritePatchGroup(
		std::span<const PatchSiteAnchor> a_sites,
		std::span<const std::uint8_t> a_patch) noexcept
	{
		const auto runtime = static_cast<std::size_t>(REX::FModule::GetRuntimeIndex());
		std::vector<std::uintptr_t> sites;
		for (const auto& anchor : a_sites) {
			const auto site = RuntimeSite(anchor.function, anchor.offset);
			const auto expected = anchor.target.runtime[runtime];
			if (!InsideText(site, expected.size()) ||
				std::memcmp(reinterpret_cast<const void*>(site), expected.data(), expected.size()) != 0) {
				return std::unexpected(std::format(
					"{}: {} does not hold the expected bytes at {:#x}", anchor.name, RuntimeLabel(), site));
			}
			sites.push_back(site);
		}
		for (std::size_t i = 0; i < sites.size(); ++i) {
			if (auto written = WriteVerifiedPatch(sites[i], a_patch); !written) {
				for (std::size_t j = 0; j < i; ++j)
					(void)WriteVerifiedPatch(sites[j], a_sites[j].target.runtime[runtime].first(a_patch.size()));
				return written;
			}
		}
		return {};
	}

	std::expected<void, std::string> RedirectContextCall(
		std::uintptr_t a_site,
		std::uintptr_t a_thunk) noexcept
	{
		return RedirectBranch<REL::ASM::CALL5, 6>(a_site, a_thunk, "call");
	}

	std::expected<void, std::string> RedirectContextCalls(
		std::span<const ContextCallRedirect> a_redirects)
	{
		const auto sites = ResolveAll(a_redirects, &ContextCallRedirect::anchor);
		if (!sites)
			return std::unexpected(sites.error());
		for (std::size_t i = 0; i < sites->size(); ++i) {
			if (auto redirected = RedirectContextCall((*sites)[i], a_redirects[i].thunk); !redirected)
				return redirected;
		}
		return {};
	}

	std::expected<void, std::string> RedirectContextIndirectCall(
		std::uintptr_t a_site,
		std::uintptr_t a_thunk) noexcept
	{
		return RedirectBranch<REL::ASM::CALL5, kIndirectCallLength>(a_site, a_thunk, "call");
	}

	std::expected<void, std::string> RedirectContextTailJump(
		std::uintptr_t a_site,
		std::uintptr_t a_thunk) noexcept
	{
		return RedirectBranch<REL::ASM::JMP5, kIndirectCallLength>(a_site, a_thunk, "tail jump");
	}
}
