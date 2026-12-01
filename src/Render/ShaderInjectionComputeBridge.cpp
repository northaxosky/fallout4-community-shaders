#include "Render/ShaderInjection.h"
#include "RE/B/BSComputeShader.h"

#include "Log.h"
#include "LogThrottle.h"
#include "Render/EngineCallSite.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjectionInternal.h"
#include "Render/SharedData.h"
#include "Utils/CSUtil.h"

#include <atomic>
#include <cstring>
#include <d3d11.h>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>
#include <utility>

namespace cs::engine
{
	using namespace injection;

	namespace
	{
		auto* L = cs::log::Get("cs.render.shaderinjection");

		// The engine tail survives D3D11's lazy dispatch-table replacement.
		constexpr ContextTailJumpSiteAnchor kRunComputeShaderDispatchTail{
			.name = "RunComputeShader -> ID3D11DeviceContext::Dispatch tail jump",
			.function = RE::ID::BSGraphics::Renderer::RunComputeShader,
			.offset = { 0xAB, 0xAB, 0xAB },
			.target = { 0x148 }
		};

		std::mutex g_computeDispatchBridgeInstallMutex;
		std::atomic<std::uintptr_t> g_computeDispatchBridgeTail{ 0 };
		std::atomic<ID3D11DeviceContext*> g_computeDispatchContext{ nullptr };
		std::array<std::uint8_t, 7> g_computeDispatchBridgePatch{};
		std::atomic_uint64_t g_computeBridgeCalls{ 0 };
		std::atomic_uint64_t g_computeMatchingDispatches{ 0 };
		std::atomic_uint64_t g_computeContextRejections{ 0 };
		std::atomic_uint64_t g_computePhaseRejections{ 0 };
		std::atomic_uint64_t g_computeShaderRejections{ 0 };

		// Set by the compute bind hook for the dispatch RunComputeShader makes next.
		struct ComputeBinding
		{
			ShaderInjectionTarget target = ShaderInjectionTarget::kCount;
			std::shared_ptr<NativeVariant> variant;
		};
		thread_local ComputeBinding t_computeBound;

		// The target whose compute binds run before this dispatch; counts misses.
		const PublishedTarget* RouteComputeDispatch(
			ID3D11DeviceContext* a_context,
			const PublishedPlan* a_plan,
			ComputeBinding& a_owner) noexcept
		{
			if (a_context != g_computeDispatchContext.load(std::memory_order_acquire)) {
				Tally(g_computeContextRejections);
				return nullptr;
			}
			if (!a_plan) {
				Tally(g_computeShaderRejections);
				return nullptr;
			}
			a_owner = std::exchange(t_computeBound, {});
			const auto* target = a_owner.target == ShaderInjectionTarget::kCount ? nullptr : FindPublishedTarget(*a_plan, a_owner.target);
			if (!target) {
				Tally(g_computeShaderRejections);
				return nullptr;
			}
			Tally(g_computeMatchingDispatches);
			if ((target->contributedStages & ShaderStageBit(ShaderStage::kCompute)) == 0)
				return nullptr;
			if (a_owner.target != ShaderInjectionTarget::kDfTiledLighting || !render::IsDeferredLightsActive() || !render::IsSharedDataReady()) {
				Tally(g_computePhaseRejections);
				return nullptr;
			}
			return target;
		}

		void STDMETHODCALLTYPE RunComputeShaderDispatchBridge(
			ID3D11DeviceContext* a_context,
			UINT a_threadGroupCountX,
			UINT a_threadGroupCountY,
			UINT a_threadGroupCountZ) noexcept
		{
			Tally(g_computeBridgeCalls);
			if (!a_context) {
				Tally(g_computeContextRejections);
				return;
			}
			const auto plan = GetService().published.load(std::memory_order_acquire);
			ComputeBinding owner;
			if (const auto* target = RouteComputeDispatch(a_context, plan.get(), owner)) {
				const util::ScopedValue variantScope{ t_activeVariant, owner.variant.get() };
				// FO4 rebuilds the native low-slot inputs for each tiled dispatch.
				ScopedShaderInjectionBindings contributionBindings(ShaderStage::kCompute);
				DispatchPublishedTarget(*target, ShaderStage::kCompute, a_context);
				a_context->Dispatch(a_threadGroupCountX, a_threadGroupCountY, a_threadGroupCountZ);
				return;
			}
			a_context->Dispatch(a_threadGroupCountX, a_threadGroupCountY, a_threadGroupCountZ);
		}

		bool IsRelativeBranchReachable(
			std::uintptr_t a_source,
			std::uintptr_t a_target) noexcept
		{
			const auto displacement =
				static_cast<std::int64_t>(a_target) - static_cast<std::int64_t>(
														  a_source + sizeof(REL::ASM::JMP5));
			return displacement >= std::numeric_limits<std::int32_t>::min() && displacement <= std::numeric_limits<std::int32_t>::max();
		}

		bool InstallComputeDispatchBridge(ID3D11DeviceContext* a_immediateContext) noexcept
		{
			std::scoped_lock lock(g_computeDispatchBridgeInstallMutex);
			const auto installedTail =
				g_computeDispatchBridgeTail.load(
					std::memory_order_acquire);
			if (installedTail != 0) {
				return g_computeDispatchContext.load(std::memory_order_acquire) == a_immediateContext && std::memcmp(reinterpret_cast<const void*>(installedTail), g_computeDispatchBridgePatch.data(), g_computeDispatchBridgePatch.size()) == 0;
			}

			const auto tail = ResolveCallSite(kRunComputeShaderDispatchTail);
			if (!tail) {
				L->error("RunComputeShader dispatch bridge installation refused: {}", tail.error());
				return false;
			}
			const auto site = *tail;

			try {
				auto& trampoline = REL::GetTrampoline();
				if (trampoline.free_size() < sizeof(REL::ASM::JMP14)) {
					L->error(
						"RunComputeShader dispatch bridge installation failed: "
						"insufficient trampoline space.");
					return false;
				}
				const auto branch = trampoline.allocate_branch5(
					reinterpret_cast<std::uintptr_t>(
						&RunComputeShaderDispatchBridge));
				if (!IsRelativeBranchReachable(
						site, branch)) {
					L->error(
						"RunComputeShader dispatch bridge installation failed: "
						"the allocated branch is outside rel32 range.");
					return false;
				}

				const REL::ASM::JMP5 jump(site, branch);
				const auto patch = WriteBranchPatch<7>(site, jump);
				if (!patch) {
					L->error(
						"RunComputeShader dispatch bridge installation failed: {}",
						patch.error());
					return false;
				}

				g_computeDispatchBridgePatch = *patch;
				g_computeDispatchContext.store(
					a_immediateContext, std::memory_order_release);
				g_computeDispatchBridgeTail.store(
					site, std::memory_order_release);
				return true;
			} catch (const std::exception& e) {
				L->error(
					"RunComputeShader dispatch bridge installation failed: {}",
					e.what());
			} catch (...) {
				L->error(
					"RunComputeShader dispatch bridge installation failed: "
					"unknown exception.");
			}
			return false;
		}
	}

	bool EnsureComputeDispatchBridgeInstalled(
		ID3D11DeviceContext* a_immediateContext) noexcept
	{
		if (!a_immediateContext) {
			L->error(
				"RunComputeShader dispatch bridge installation failed: "
				"no immediate context.");
			return false;
		}

		const auto installedTail =
			g_computeDispatchBridgeTail.load(
				std::memory_order_acquire);
		if (installedTail != 0) {
			const bool sameContext =
				g_computeDispatchContext.load(
					std::memory_order_acquire) == a_immediateContext;
			if (!sameContext) {
				L->error(
					"RunComputeShader dispatch bridge rejects a replacement "
					"context; device recreation is unsupported for this process.");
			}
			return sameContext && ComputeDispatchBridgeInstalled();
		}

		if (!InstallComputeDispatchBridge(a_immediateContext))
			return false;

		L->info(
			"RunComputeShader dispatch bridge installed at {:#x} for "
			"immediate context {:#x}.",
			g_computeDispatchBridgeTail.load(
				std::memory_order_acquire),
			reinterpret_cast<std::uintptr_t>(a_immediateContext));
		return true;
	}

	bool ComputeDispatchBridgeInstalled() noexcept
	{
		return g_computeDispatchBridgeTail.load(std::memory_order_acquire) != 0 &&
		       g_computeDispatchContext.load(std::memory_order_acquire) != nullptr;
	}

	ComputeDispatchBridgeStatus GetComputeDispatchBridgeStatus() noexcept
	{
		return {
			.installed = ComputeDispatchBridgeInstalled(),
			.bridgeCalls = g_computeBridgeCalls.load(
				std::memory_order_relaxed),
			.matchingDispatches = g_computeMatchingDispatches.load(
				std::memory_order_relaxed),
			.contextRejections = g_computeContextRejections.load(
				std::memory_order_relaxed),
			.phaseRejections = g_computePhaseRejections.load(
				std::memory_order_relaxed),
			.shaderRejections = g_computeShaderRejections.load(
				std::memory_order_relaxed)
		};
	}

	RE::BSGraphics::ComputeShader* ResolveNativeComputeShaderBinding(
		RE::BSGraphics::ComputeShader* a_nativeCompute) noexcept
	{
		t_computeBound = {};
		if (!a_nativeCompute || !a_nativeCompute->shader)
			return a_nativeCompute;
		try {
			const auto plan =
				GetService().published.load(std::memory_order_acquire);
			if (!plan)
				return a_nativeCompute;

			std::optional<NativeVariantKey> owner;
			{
				auto& service = GetService();
				std::scoped_lock lock(service.nativeVariantMutex);
				const auto found = service.nativeComputeOwners.find(
					reinterpret_cast<ID3D11ComputeShader*>(
						a_nativeCompute->shader));
				if (found != service.nativeComputeOwners.end())
					owner = found->second;
			}
			if (!owner)
				return a_nativeCompute;
			Tally(GetService().runtime[ToIndex(owner->family.target)].computeBindCalls);
			if (!ShaderEnabled(owner->family.target))
				return a_nativeCompute;
			const auto* target =
				FindPublishedTarget(*plan, owner->family.target);
			if (!target)
				return a_nativeCompute;

			const bool hasFeatureBindings =
				(target->contributedStages & ShaderStageBit(ShaderStage::kCompute)) != 0;
			if (hasFeatureBindings && (owner->family.target != ShaderInjectionTarget::kDfTiledLighting || !render::IsDeferredLightsActive() || !ComputeDispatchBridgeInstalled())) {
				Tally(g_computePhaseRejections);
				return a_nativeCompute;
			}

			auto& runtime =
				GetService().runtime[ToIndex(owner->family.target)];
			Tally(runtime.matches);
			AcquireOutcome outcome;
			auto* replacement =
				AcquireNativeReplacementWrapper<
					RE::BSGraphics::ComputeShader,
					ID3D11ComputeShader>(
					*plan,
					*target,
					*owner,
					a_nativeCompute,
					&outcome);
			if (!replacement)
				return a_nativeCompute;
			t_computeBound = { owner->family.target, std::move(outcome.variant) };
			Tally(runtime.substitutions);
			return replacement;
		} catch (const std::exception& e) {
			CS_LOG_EVERY_MS(
				L,
				2000,
				spdlog::level::warn,
				"Native compute descriptor routing failed: {}.",
				e.what());
		} catch (...) {
			CS_LOG_EVERY_MS(
				L,
				2000,
				spdlog::level::warn,
				"Native compute descriptor routing failed.");
		}
		return a_nativeCompute;
	}

	void ObserveNativeComputeOwner(
		const RE::BSComputeShader* a_owner,
		ShaderInjectionTarget a_target,
		std::string_view a_nativeName,
		bool a_streamIsGood) noexcept
	{
		if (!a_owner || !IsValidTarget(a_target))
			return;
		try {
			for (auto* entry : a_owner->computeShaders) {
				if (!entry || !entry->shader)
					continue;
				RecordNativeComputeShader(
					{ .family = { .target = a_target, .nativeName = std::string(a_nativeName) },
						.stage = ShaderStage::kCompute,
						.descriptor = entry->id },
					reinterpret_cast<ID3D11ComputeShader*>(
						entry->shader),
					a_streamIsGood);
			}
		} catch (...) {
			CS_LOG_EVERY_MS(
				L,
				2000,
				spdlog::level::warn,
				"Native standalone compute observation failed.");
		}
	}
}
