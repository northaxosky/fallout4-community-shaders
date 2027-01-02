#include "Render/ShaderInjection.h"

#include "Log.h"
#include "LogThrottle.h"
#include "Render/Engine.h"
#include "Render/ForwardDraw.h"
#include "Render/FrameState.h"
#include "Render/RendererContext.h"
#include "Render/RuntimeCallback.h"
#include "Render/ShaderInjectionInternal.h"
#include "Render/SharedData.h"
#include "Render/TemporalPipeline.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <d3d11.h>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>
#include <utility>

namespace cs::engine
{
	using namespace injection;

	namespace
	{
		auto* L = cs::log::Get("cs.render.shaderinjection");

		thread_local ScopedShaderInjectionBindings* t_bindings = nullptr;
		thread_local std::uint16_t t_samplerMask = UINT16_MAX;
		thread_local ShaderInjectionDrawMetrics t_drawMetrics;
		thread_local bool t_drawFrameStarted = false;
		std::mutex g_drawMetricsMutex;
		ShaderInjectionDrawMetrics g_completedDrawMetrics;
		ShaderStage ActiveBindingStage() noexcept
		{
			return t_bindings ? t_bindings->GetStage() : ShaderStage::kPixel;
		}

		void RecordShaderInjectionD3DBinds(std::uint32_t a_count = 1) noexcept
		{
			if (t_bindings && ActiveBindingStage() == ShaderStage::kPixel)
				Tally(t_drawMetrics.d3dBinds, a_count);
		}

		// Engine-facts: PS shadow state owns t0-t15/s0-s15 and b0-b2/b12/b13 only.
		constexpr bool EngineOwnsPixelSlot(ShaderResourceType a_type, UINT a_slot) noexcept
		{
			switch (a_type) {
			case ShaderResourceType::kShaderResource:
				return a_slot < 16;
			case ShaderResourceType::kConstantBuffer:
				return a_slot <= 2 || a_slot == 12 || a_slot == 13;
			default:
				return true;
			}
		}

		// Engine-unowned pixel slots persist, so they bind through the change cache.
		bool UsesDrawBindingCache(ShaderResourceType a_type, UINT a_start, UINT a_count) noexcept
		{
			if (ActiveBindingStage() != ShaderStage::kPixel)
				return false;
			for (UINT slot = a_start; slot < a_start + a_count; ++slot)
				if (EngineOwnsPixelSlot(a_type, slot))
					return false;
			return true;
		}

		// One restore call per contiguous slot run; releases each capture.
		template <class Entry>
		std::uint32_t RestoreRuns(ID3D11DeviceContext* a_context, ShaderStage a_stage, std::span<Entry> a_entries) noexcept
		{
			std::array<decltype(Entry::value), D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT> values{};
			std::uint32_t calls = 0;
			for (std::size_t i = 0; i < a_entries.size();) {
				std::size_t run = 0;
				while (i + run < a_entries.size() && a_entries[i + run].slot == a_entries[i].slot + run) {
					values[run] = a_entries[i + run].value;
					++run;
				}
				SetStageBindings(a_context, a_stage, a_entries[i].slot, static_cast<UINT>(run), values.data());
				for (std::size_t j = 0; j < run; ++j)
					if (values[j])
						values[j]->Release();
				++calls;
				i += run;
			}
			return calls;
		}

		void CaptureBindings(ID3D11DeviceContext* a_context, ShaderResourceType a_type, UINT a_start, UINT a_count) noexcept
		{
			if (!t_bindings)
				return;
			for (UINT slot = a_start; slot < a_start + a_count; ++slot) {
				t_bindings->Capture(a_context, a_type, slot);
			}
		}

		// PS samplers left bound across draws; the engine's dirty mask restores them.
		struct SamplerOverrides
		{
			std::uint16_t mask = 0;
			std::array<ID3D11SamplerState*, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT> values{};
		};

		// Logical outputs; the engine leaves DIRTY_RENDERTARGET set when unchanged.
		using RE::BSGraphics::RendererShadowState;
		constexpr std::size_t kOutputStateBegin = offsetof(RendererShadowState, readOnlyDepth);
		constexpr std::size_t kOutputStateEnd = offsetof(RendererShadowState, currentRenderTargetIndex);
		static_assert(offsetof(RendererShadowState, renderTargets) > kOutputStateBegin &&
					  offsetof(RendererShadowState, setDepthStencilMode) < kOutputStateEnd);
		using OutputState = std::array<std::byte, kOutputStateEnd - kOutputStateBegin>;
		thread_local std::optional<OutputState> t_committedOutputs;

		bool OutputsChanged(const RendererShadowState& a_state) noexcept
		{
			OutputState current;
			std::memcpy(current.data(), reinterpret_cast<const std::byte*>(&a_state) + kOutputStateBegin, current.size());
			if (t_committedOutputs == current)
				return false;
			t_committedOutputs = current;
			return true;
		}

		struct ResolvedBinding;

		// Last binding SetShaders resolved on this thread; null when unknown.
		thread_local const ResolvedBinding* t_bound = nullptr;
		thread_local const ScopedShaderDefine* t_scopedDefine = nullptr;

		// The engine draw flush whose injection dispatch is running.
		struct EngineDrawFlushState
		{
			NativeVariant* variant = nullptr;
			// PS sampler slots the engine resubmits during this flush.
			std::uint16_t resubmitted = 0;
			std::uint16_t requested = 0;
		};

		thread_local SamplerOverrides t_samplerOverrides;
		thread_local EngineDrawFlushState t_engineFlush;
		std::atomic_bool g_engineSamplerRestore{ true };

		RE::BSGraphics::RendererShadowState* GetEngineShadowState() noexcept
		{
			auto* context = GetActiveContext();
			return context ? &context->shadowState : nullptr;
		}

		void ReleaseSamplerOverrides(RE::BSGraphics::RendererShadowState* a_state) noexcept
		{
			if (!t_samplerOverrides.mask)
				return;
			if (a_state)
				a_state->psSamplerModifiedBits |= t_samplerOverrides.mask;
			t_samplerOverrides = {};
		}

		void BindEngineFlushSampler(EngineDrawFlushState& a_flush, ID3D11DeviceContext* a_context, UINT a_slot, ID3D11SamplerState* a_sampler) noexcept
		{
			auto& overrides = t_samplerOverrides;
			const auto bit = static_cast<std::uint16_t>(1u << a_slot);
			a_flush.requested |= bit;
			if ((overrides.mask & bit) && overrides.values[a_slot] == a_sampler && !(a_flush.resubmitted & bit))
				return;
			a_context->PSSetSamplers(a_slot, 1, &a_sampler);
			RecordShaderInjectionD3DBinds();
			overrides.mask |= bit;
			overrides.values[a_slot] = a_sampler;
		}
	}

	void BindInjectionShaderResources(ID3D11DeviceContext* a_context, UINT a_start, UINT a_count, ID3D11ShaderResourceView* const* a_values) noexcept
	{
		if (UsesDrawBindingCache(ShaderResourceType::kShaderResource, a_start, a_count)) {
			RecordShaderInjectionD3DBinds(BindDrawShaderResources(a_context, ShaderStage::kPixel, a_start, a_count, a_values));
			return;
		}
		CaptureBindings(a_context, ShaderResourceType::kShaderResource, a_start, a_count);
		SetStageBindings(a_context, ActiveBindingStage(), a_start, a_count, a_values);
		RecordShaderInjectionD3DBinds();
	}

	void BindInjectionSamplers(ID3D11DeviceContext* a_context, UINT a_start, UINT a_count, ID3D11SamplerState* const* a_values) noexcept
	{
		for (UINT slot = a_start; slot < a_start + a_count; ++slot) {
			const bool pixel = ActiveBindingStage() == ShaderStage::kPixel;
			if (pixel && (t_samplerMask & (1u << slot)) == 0)
				continue;
			if (pixel && t_engineFlush.variant) {
				BindEngineFlushSampler(t_engineFlush, a_context, slot, a_values[slot - a_start]);
			} else if (t_bindings) {
				t_bindings->BindSampler(a_context, slot, a_values[slot - a_start]);
			} else {
				a_context->PSSetSamplers(slot, 1, &a_values[slot - a_start]);
				RecordShaderInjectionD3DBinds();
			}
		}
	}

	void BindInjectionConstantBuffers(ID3D11DeviceContext* a_context, UINT a_start, UINT a_count, ID3D11Buffer* const* a_values) noexcept
	{
		if (UsesDrawBindingCache(ShaderResourceType::kConstantBuffer, a_start, a_count)) {
			BindHostConstantBuffers(a_context, ShaderStage::kPixel, a_start, a_count, a_values);
			return;
		}
		CaptureBindings(a_context, ShaderResourceType::kConstantBuffer, a_start, a_count);
		SetStageBindings(a_context, ActiveBindingStage(), a_start, a_count, a_values);
		RecordShaderInjectionD3DBinds();
	}

	void BindHostConstantBuffers(ID3D11DeviceContext* a_context, ShaderStage a_stage, UINT a_start, UINT a_count, ID3D11Buffer* const* a_values) noexcept
	{
		RecordShaderInjectionD3DBinds(BindDrawConstantBuffers(a_context, a_stage, a_start, a_count, a_values));
	}

	bool CaptureShaderInjectionBlendState(ID3D11DeviceContext* a_context) noexcept
	{
		CaptureBindings(a_context, ShaderResourceType::kBlendState, 0, 1);
		return t_bindings != nullptr;
	}

	void CaptureShaderInjectionRenderTargets(ID3D11DeviceContext* a_context) noexcept
	{
		CaptureBindings(a_context, ShaderResourceType::kRenderTarget, 0, 1);
	}

	void OverrideInjectionFrameShaderResource(ID3D11DeviceContext* a_context, UINT a_slot, ID3D11ShaderResourceView* a_value) noexcept
	{
		if (!t_bindings)
			return;
		t_bindings->Capture(a_context, ShaderResourceType::kShaderResource, a_slot, true);
		a_context->PSSetShaderResources(a_slot, 1, &a_value);
		RecordShaderInjectionD3DBinds();
	}

	void InvalidateShaderInjectionBindings() noexcept
	{
		InvalidateFrameBindings();
		ReleaseSamplerOverrides(GetEngineShadowState());
		t_bound = nullptr;
	}

	void ClearBoundShaderBinding() noexcept
	{
		t_bound = nullptr;
	}

	void BeginShaderInjectionFrame(std::uint32_t a_frame) noexcept
	{
		if (t_drawFrameStarted && t_drawMetrics.frame == a_frame)
			return;
		if (g_collectMetrics.load(std::memory_order_relaxed)) {
			std::scoped_lock lock(g_drawMetricsMutex);
			t_drawMetrics.frameBindings = GetFrameBindingMetrics();
			g_completedDrawMetrics = t_drawMetrics;
		}
		for (auto& runtime : GetService().runtime)
			runtime.frameNativeDraws.store(0, std::memory_order_relaxed);
		const bool collect = telemetry::pump::Enabled();
		g_collectMetrics.store(collect, std::memory_order_relaxed);
		t_drawMetrics = { .frame = a_frame };
		ResetFrameBindings(collect);
		ReleaseSamplerOverrides(GetEngineShadowState());
		t_committedOutputs.reset();
		t_drawFrameStarted = true;
	}

	ScopedShaderInjectionBindings::ScopedShaderInjectionBindings(ShaderStage a_stage) noexcept :
		_stage(a_stage),
		_previous(std::exchange(t_bindings, this))
	{}

	ScopedShaderInjectionBindings::~ScopedShaderInjectionBindings() noexcept
	{
		const auto finish = [this] {
			t_bindings = _previous;
			if (_stage == ShaderStage::kPixel && (!_previous || _previous->GetStage() != ShaderStage::kPixel))
				Tally(t_drawMetrics.scopes);
		};
		if (!_context) {
			finish();
			return;
		}
		std::uint32_t calls = 0;
		if (_targetsCaptured) {
			_context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, _targets, _depth);
			for (auto* target : _targets)
				if (target)
					target->Release();
			if (_depth)
				_depth->Release();
			++calls;
		}
		if (_blendCaptured) {
			_context->OMSetBlendState(_blend, _blendFactor, _sampleMask);
			if (_blend)
				_blend->Release();
			++calls;
		}
		calls += RestoreRuns(_context, _stage, std::span(_buffers).first(_bufferCount));
		calls += RestoreRuns(_context, _stage, std::span(_resources).first(_resourceCount));
		calls += RestoreRuns(_context, _stage, std::span(_samplers).first(_samplerCount));
		if (_stage == ShaderStage::kPixel) {
			Tally(t_drawMetrics.restores, _bufferCount + _resourceCount + _samplerCount + (_blendCaptured ? 1u : 0u));
			Tally(t_drawMetrics.d3dBinds, calls);
		}
		finish();
	}

	void ScopedShaderInjectionBindings::Capture(
		ID3D11DeviceContext* a_context, ShaderResourceType a_type, std::uint32_t a_slot, bool a_frameOwned) noexcept
	{
		if (!a_context)
			return;
		if (!_context)
			_context = a_context;
		{
			if (!a_frameOwned && _stage == ShaderStage::kPixel && !EngineOwnsPixelSlot(a_type, a_slot))
				return;
			if (a_type == ShaderResourceType::kRenderTarget && !_targetsCaptured) {
				_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, _targets, &_depth);
				_targetsCaptured = true;
				if (_stage == ShaderStage::kPixel)
					Tally(t_drawMetrics.captures);
			}
			if (a_type == ShaderResourceType::kBlendState && !_blendCaptured) {
				_context->OMGetBlendState(&_blend, _blendFactor, &_sampleMask);
				_blendCaptured = true;
				if (_stage == ShaderStage::kPixel)
					Tally(t_drawMetrics.captures);
			}
			if (a_type == ShaderResourceType::kShaderResource &&
				std::ranges::none_of(std::span(_resources).first(_resourceCount), [&](const auto& r) { return r.slot == a_slot; })) {
				auto& resource = _resources[_resourceCount++];
				resource = { a_slot, nullptr };
				if (_stage == ShaderStage::kPixel)
					Tally(t_drawMetrics.captures);
				GetStageBindings(_context, _stage, a_slot, 1, &resource.value);
			} else if (a_type == ShaderResourceType::kConstantBuffer &&
					   std::ranges::none_of(std::span(_buffers).first(_bufferCount), [&](const auto& b) { return b.slot == a_slot; })) {
				auto& buffer = _buffers[_bufferCount++];
				buffer = { a_slot, nullptr };
				if (_stage == ShaderStage::kPixel)
					Tally(t_drawMetrics.captures);
				GetStageBindings(_context, _stage, a_slot, 1, &buffer.value);
			}
		}
	}

	void ScopedShaderInjectionBindings::BindSampler(
		ID3D11DeviceContext* a_context, std::uint32_t a_slot, ID3D11SamplerState* a_sampler) noexcept
	{
		auto samplers = std::span(_samplers).first(_samplerCount);
		const auto found = std::ranges::find(samplers, a_slot, &Sampler::slot);
		auto* binding = found == samplers.end() ? nullptr : &*found;
		if (!binding) {
			ID3D11SamplerState* original = nullptr;
			GetStageBindings(a_context, _stage, a_slot, 1, &original);
			if (original == a_sampler) {
				if (original)
					original->Release();
				return;
			}
			_context = a_context;
			binding = &_samplers[_samplerCount++];
			*binding = { a_slot, original, original };
			if (_stage == ShaderStage::kPixel)
				Tally(t_drawMetrics.captures);
		}
		if (binding->current == a_sampler)
			return;
		// No engine flush; the override is undone after this draw.
		SetStageBindings(a_context, _stage, a_slot, 1, &a_sampler);
		binding->current = a_sampler;
		RecordShaderInjectionD3DBinds();
	}

	ShaderInjectionDrawMetrics injection::CompletedDrawMetrics() noexcept
	{
		std::scoped_lock lock(g_drawMetricsMutex);
		return g_completedDrawMetrics;
	}

	void injection::DispatchPublishedTarget(
		const PublishedTarget& a_target,
		ShaderStage a_stage,
		ID3D11DeviceContext* a_context) noexcept
	{
		auto& runtime = GetService().runtime[ToIndex(a_target.id)];
		for (const auto& bind : a_target.binds) {
			if ((bind.stages & ShaderStageBit(a_stage)) == 0)
				continue;
			if (bind.owner && !bind.whileDisabled && !bind.owner->IsEnabled())
				continue;
			render::RunRenderCallback(bind.owner, kTargets[ToIndex(a_target.id)].name, [&] {
				bind.callback(a_context);
				Tally(runtime.dispatches);
			});
		}
	}

	namespace
	{
		void DispatchTarget(
			const PublishedTarget& a_target,
			ID3D11DeviceContext* a_context,
			util::ShaderResourceUse a_samplers) noexcept
		{
			const auto previousMask = std::exchange(t_samplerMask, a_samplers.declared);
			if (a_samplers.Binds(render::kLinearClampSamplerSlot)) {
				auto* sampler = render::GetLinearClampSampler();
				BindInjectionSamplers(a_context, render::kLinearClampSamplerSlot, 1, &sampler);
			}
			Tally(GetService().runtime[ToIndex(a_target.id)].draws);
			if (render::forward_draw::Covers(a_target.id))
				render::forward_draw::BindDescriptor(a_context);
			DispatchPublishedTarget(a_target, ShaderStage::kPixel, a_context);
			for (const auto& finalize : GetService().finalizers[ToIndex(a_target.id)])
				render::RunRenderCallback(nullptr, kTargets[ToIndex(a_target.id)].name, [&] { finalize(a_context); });
			t_samplerMask = previousMask;
		}

		struct BindingKey
		{
			const void* vertex = nullptr;
			const void* pixel = nullptr;
			std::uint32_t vertexId = 0;
			std::uint32_t pixelId = 0;
			const ScopedShaderDefine* scoped = nullptr;

			bool operator==(const BindingKey&) const = default;
		};

		struct BindingKeyHash
		{
			std::size_t operator()(const BindingKey& a_key) const noexcept
			{
				auto value = std::hash<const void*>{}(a_key.vertex);
				value = value * 131U + std::hash<const void*>{}(a_key.pixel);
				value = value * 131U + a_key.vertexId;
				value = value * 131U + a_key.pixelId;
				return value * 131U + std::hash<const void*>{}(a_key.scoped);
			}
		};

		// One SetShaders outcome; pending and disabled results are cached too.
		struct ResolvedBinding
		{
			NativeGraphicsShaderBinding native;
			NativeGraphicsShaderBinding replaced;
			RE::BSShader* shader = nullptr;
			std::shared_ptr<const NativeShaderFamilyContext> family;
			ShaderInjectionTarget target = ShaderInjectionTarget::kCount;
			std::uint32_t vertexId = 0;
			std::uint32_t pixelId = 0;
			const ScopedShaderDefine* scoped = nullptr;
			std::uint8_t matches = 0;
			bool resolved = false;
			bool cinematicPixel = false;
			const PublishedTarget* published = nullptr;
			// Set only when the engine will run the replacement pixel shader.
			std::shared_ptr<NativeVariant> pixelVariant;
			std::unique_ptr<TonemapBindings> tonemap;
			std::array<PendingCompile, 2> pending;

			bool PendingDone() const noexcept
			{
				return std::ranges::any_of(pending, [](const auto& a_compile) {
					return a_compile.variant && a_compile.Done();
				});
			}
		};

		NativeVariantKey MakeVariantKey(const ResolvedBinding& a_entry, NativeVariantKey a_key)
		{
			if (a_entry.scoped && ScopedDefineReaches(*a_entry.scoped, a_key))
				a_key.scoped = a_entry.scoped;
			return a_key;
		}

		void ResolveBinding(const PublishedPlan* a_plan, ResolvedBinding& a_entry) noexcept
		{
			a_entry.resolved = true;
			a_entry.replaced = a_entry.native;
			a_entry.matches = 0;
			a_entry.published = nullptr;
			a_entry.pixelVariant.reset();
			a_entry.tonemap = {};
			a_entry.pending = {};
			const auto& family = *a_entry.family;
			const auto& native = a_entry.native;
			try {
				const auto* target = a_plan ? FindPublishedTarget(*a_plan, family.target) : nullptr;
				if (!target)
					return;
				a_entry.published = target;
				const bool requiresGraphicsPair = std::ranges::any_of(target->contributions, [](const auto& contribution) {
					return contribution.requiresGraphicsPair;
				});
				std::size_t pendingCount = 0;
				const auto notePending = [&](AcquireOutcome& a_outcome) {
					if (a_outcome.pending.variant)
						a_entry.pending[pendingCount++] = std::move(a_outcome.pending);
				};

				AcquireOutcome pixel;
				if (native.vertex && native.vertex->id == a_entry.vertexId) {
					++a_entry.matches;
					AcquireOutcome outcome;
					if (auto* replacement =
							AcquireNativeReplacementWrapper<RE::BSGraphics::VertexShader, ID3D11VertexShader>(
								*a_plan, *target,
								MakeVariantKey(a_entry, { family, ShaderStage::kVertex, a_entry.vertexId }),
								native.vertex, &outcome)) {
						a_entry.replaced.vertex = replacement;
					}
					notePending(outcome);
				}
				if (native.pixel && native.pixel->id == a_entry.pixelId) {
					++a_entry.matches;
					const auto key = MakeVariantKey(a_entry, { family, ShaderStage::kPixel, a_entry.pixelId,
																 NativePixelForcesEarlyDepthStencil(native.pixel) });
					if (auto* replacement =
							AcquireNativeReplacementWrapper<RE::BSGraphics::PixelShader, ID3D11PixelShader>(
								*a_plan, *target,
								key,
								native.pixel, &pixel)) {
						a_entry.replaced.pixel = replacement;
					}
					notePending(pixel);
					if (family.target == ShaderInjectionTarget::kImageSpace && !requiresGraphicsPair)
						a_entry.tonemap = ResolveCinematicTonemap(*target, key, native.pixel);
				}
				// Host-added interpolators cannot pair a replacement with a native stage.
				if (requiresGraphicsPair && (a_entry.replaced.vertex == native.vertex || a_entry.replaced.pixel == native.pixel))
					a_entry.replaced = native;
				if (a_entry.replaced.pixel != native.pixel)
					a_entry.pixelVariant = std::move(pixel.variant);
			} catch (const std::exception& e) {
				a_entry.resolved = false;
				CS_LOG_EVERY_MS(
					L,
					2000,
					spdlog::level::warn,
					"Native shader descriptor routing failed: {}.",
					e.what());
			} catch (...) {
				a_entry.resolved = false;
				CS_LOG_EVERY_MS(
					L,
					2000,
					spdlog::level::warn,
					"Native shader descriptor routing failed.");
			}
		}

		// Per-thread so the per-draw path takes no lock; cleared when the epoch moves.
		struct BindingCache
		{
			std::uint64_t epoch = UINT64_MAX;
			// Keeps the targets that entries point into alive for the epoch.
			std::shared_ptr<const PublishedPlan> plan;
			std::unordered_map<BindingKey, ResolvedBinding, BindingKeyHash> entries;
		};
		thread_local BindingCache t_bindingCache;
	}

	NativeGraphicsShaderBinding ResolveNativeGraphicsShaderBinding(
		RE::BSShader* a_shader,
		std::uint32_t a_vertexShaderId,
		std::uint32_t a_pixelShaderId,
		RE::BSGraphics::VertexShader* a_nativeVertex,
		RE::BSGraphics::PixelShader* a_nativePixel) noexcept
	{
		const NativeGraphicsShaderBinding native{
			.vertex = a_nativeVertex,
			.pixel = a_nativePixel
		};
		auto& service = GetService();
		auto& cache = t_bindingCache;
		const auto epoch = service.bindingEpoch.load(std::memory_order_acquire);
		if (cache.epoch != epoch) {
			t_bound = nullptr;
			cache.entries.clear();
			cache.plan = service.published.load(std::memory_order_acquire);
			cache.epoch = epoch;
		}
		Tally(t_drawMetrics.bindResolves);
		const BindingKey key{ a_nativeVertex, a_nativePixel, a_vertexShaderId, a_pixelShaderId, t_scopedDefine };
		bool miss = false;
		auto found = cache.entries.find(key);
		if (found == cache.entries.end()) {
			miss = true;
			try {
				ResolvedBinding fresh{ .native = native, .replaced = native, .shader = a_shader, .family = FindShaderFamily(a_shader), .vertexId = a_vertexShaderId, .pixelId = a_pixelShaderId, .scoped = t_scopedDefine };
				if (fresh.family)
					fresh.target = fresh.family->target;
				found = cache.entries.emplace(key, std::move(fresh)).first;
			} catch (...) {
				t_bound = nullptr;
				return native;
			}
		}
		auto& entry = found->second;
		if (!entry.family || !ShaderEnabled(entry.target)) {
			if (miss)
				Tally(t_drawMetrics.bindResolveMisses);
			if (entry.family && native.pixel)
				service.runtime[ToIndex(entry.target)].frameNativeDraws.fetch_add(1, std::memory_order_relaxed);
			t_bound = nullptr;
			return native;
		}
		if (!entry.resolved || entry.PendingDone()) {
			miss = true;
			ResolveBinding(cache.plan.get(), entry);
		}
		if (miss)
			Tally(t_drawMetrics.bindResolveMisses);
		auto& runtime = service.runtime[ToIndex(entry.target)];
		Tally(runtime.matches, entry.matches);
		entry.cinematicPixel = false;
		if (entry.tonemap && !render::GetFrameState().mainOrLoading &&
			(!render::TemporalPipeline::Get().IsHdrContainerActive() || render::IsSharedDataReady())) {
			for (const auto& mode : *entry.tonemap) {
				if (!mode.pixel || !mode.owner->IsInjectionOperational() || !mode.owner->IsEnabled() || !mode.owner->IsHealthy() ||
					(mode.ready && !mode.ready()))
					continue;
				t_bound = &entry;
				Tally(runtime.substitutions, 1 + (entry.replaced.vertex != native.vertex));
				entry.cinematicPixel = true;
				return { entry.replaced.vertex, mode.pixel };
			}
		}
		t_bound = &entry;
		Tally(runtime.substitutions, (entry.replaced.vertex != native.vertex) + (entry.replaced.pixel != native.pixel));
		if (native.pixel && entry.replaced.pixel == native.pixel)
			runtime.frameNativeDraws.fetch_add(1, std::memory_order_relaxed);
		return entry.replaced;
	}

	namespace
	{
		// The SetShaders binding, if the engine will still draw with it.
		const ResolvedBinding* FindBoundPixelBinding() noexcept
		{
			// Direct state writes bypass SetShaders but not the shadow state.
			const auto* state = GetEngineShadowState();
			return t_bound && state && state->currentPixelShader == t_bound->replaced.pixel ? t_bound : nullptr;
		}

		const ResolvedBinding* FindBoundPixelVariant() noexcept
		{
			const auto* bound = FindBoundPixelBinding();
			return bound && bound->pixelVariant ? bound : nullptr;
		}
	}

	std::optional<NativeGraphicsShaderBinding> ResolveBoundShaderVariant(const ScopedShaderDefine* a_define) noexcept
	{
		const auto* bound = FindBoundPixelBinding();
		if (!bound || bound->scoped == a_define)
			return std::nullopt;
		const util::ScopedValue scope{ t_scopedDefine, a_define };
		return ResolveNativeGraphicsShaderBinding(bound->shader, bound->vertexId, bound->pixelId, bound->native.vertex, bound->native.pixel);
	}

	util::ScopedValue<const ScopedShaderDefine*> ScopeShaderVariantDefine(const ScopedShaderDefine& a_define) noexcept
	{
		return { t_scopedDefine, &a_define };
	}

	ScopedEngineDrawFlush::ScopedEngineDrawFlush(bool a_outputStateOnly, bool a_compute, bool a_dispatches) noexcept :
		_state(GetEngineShadowState())
	{
		if (!_state)
			return;
		using RE::BSGraphics::ShaderFlags;
		// Invalidate sets every flag after direct device work such as NVGodrays.
		const bool invalidated = _state->stateUpdateFlags == UINT32_MAX;
		if (invalidated || ((_state->stateUpdateFlags & std::to_underlying(ShaderFlags::DIRTY_RENDERTARGET)) && OutputsChanged(*_state)) || a_compute)
			InvalidateFrameBindings();
		// Output-only flushes skip the engine's slot masks.
		if (a_outputStateOnly || !g_engineSamplerRestore.load(std::memory_order_relaxed))
			return;
		const auto* bound = a_dispatches ? FindBoundPixelVariant() : nullptr;
		auto* variant = bound ? bound->pixelVariant.get() : nullptr;
		// Keep overrides this variant last requested; the engine restores the rest.
		auto& overrides = t_samplerOverrides;
		if (const auto release = static_cast<std::uint16_t>(overrides.mask & ~(variant ? variant->samplerRequests : 0))) {
			_released = release;
			_state->psSamplerModifiedBits |= release;
			overrides.mask &= static_cast<std::uint16_t>(~release);
		}
		if (variant) {
			_active = true;
			t_engineFlush = { .variant = variant, .resubmitted = static_cast<std::uint16_t>(_state->psSamplerModifiedBits) };
		}
	}

	ScopedEngineDrawFlush::~ScopedEngineDrawFlush() noexcept
	{
		const auto flush = _active ? std::exchange(t_engineFlush, {}) : EngineDrawFlushState{};
		if (!_state)
			return;
		if (_released && (_state->psSamplerModifiedBits & _released)) {
			// The flush used another shadow state; fall back to capture and restore.
			g_engineSamplerRestore.store(false, std::memory_order_relaxed);
			L->error("Engine sampler restore disabled: SetDirtyStates did not consume the dirtied PS sampler slots.");
		}
		if (!_active)
			return;
		flush.variant->samplerRequests = flush.requested;
		auto& overrides = t_samplerOverrides;
		// The engine resubmitted these slots over overrides this draw left unused.
		overrides.mask &= static_cast<std::uint16_t>(~(flush.resubmitted & ~flush.requested));
		if (const auto stale = static_cast<std::uint16_t>(overrides.mask & ~flush.requested)) {
			_state->psSamplerModifiedBits |= stale;
			overrides.mask &= static_cast<std::uint16_t>(~stale);
		}
	}

	void DispatchInjectionsForBoundPixelShader(
		ID3D11DeviceContext* a_context) noexcept
	{
		if (t_bound && t_bound->tonemap) {
			const auto* state = GetEngineShadowState();
			if (a_context && state) {
				for (const auto& mode : *t_bound->tonemap) {
					if (mode.bind && state->currentPixelShader == mode.pixel) {
						mode.bind(a_context);
						return;
					}
				}
			}
		}
		if (const auto* bound = FindBoundPixelVariant()) {
			const auto* variant = bound->pixelVariant.get();
			const util::ScopedValue scope{ t_activeVariant, variant };
			DispatchTarget(*bound->published, a_context, variant->samplers.load());
		}
	}

	bool ActiveShaderInjectionVariantHasDefine(
		ShaderInjectionTarget a_target,
		std::string_view a_define) noexcept
	{
		const auto* defines = GetActiveShaderInjectionVariantDefines(a_target);
		return defines && defines->contains(a_define);
	}

	bool ActiveShaderInjectionVariantHasAnyDefine(
		ShaderInjectionTarget a_target,
		std::span<const std::string_view> a_defines) noexcept
	{
		const auto* defines = GetActiveShaderInjectionVariantDefines(a_target);
		return defines && std::ranges::any_of(a_defines, [&](std::string_view a_define) { return defines->contains(a_define); });
	}

	bool ActiveShaderInjectionVariantBinds(
		ShaderInjectionTarget a_target,
		const render::SlotBlock& a_block) noexcept
	{
		const auto* variant = t_activeVariant;
		return variant && variant->target == a_target && variant->samplers.load().Binds(a_block);
	}

	const ShaderInjectionDefines* GetActiveShaderInjectionVariantDefines(
		ShaderInjectionTarget a_target) noexcept
	{
		const auto* variant = t_activeVariant;
		return variant && variant->target == a_target ? &variant->effectiveDefines : nullptr;
	}

	namespace
	{
		std::string DescribeVariant(const NativeVariantKey& a_key)
		{
			const auto& family = a_key.family;
			auto name = std::format("{} {} {:08X} {} {}", kTargets[ToIndex(family.target)].name, ShaderStageName(a_key.stage), a_key.descriptor,
				family.nativeClassName, a_key.scoped ? a_key.scoped->name : std::string_view{});
			for (const auto& [macro, value] : family.nativeMacros)
				name += std::format(" {}={}", macro, value);
			return name;
		}

		// Replaced variants bound since the epoch last moved, and the blocked one.
		std::map<std::string, NativeVariantKey> ActiveVariants()
		{
			std::map<std::string, NativeVariantKey> active;
			const auto blocked = GetBlockedShader();
			const auto add = [&](bool a_replaced, NativeVariantKey a_key) {
				if (auto name = DescribeVariant(a_key); a_replaced || name == blocked)
					active.emplace(std::move(name), std::move(a_key));
			};
			for (const auto& entry : t_bindingCache.entries | std::views::values) {
				if (!entry.resolved || !ShaderEnabled(entry.target))
					continue;
				add(entry.native.vertex != entry.replaced.vertex, MakeVariantKey(entry, { *entry.family, ShaderStage::kVertex, entry.vertexId }));
				add(entry.cinematicPixel || entry.native.pixel != entry.replaced.pixel, MakeVariantKey(entry, { *entry.family, ShaderStage::kPixel, entry.pixelId, NativePixelForcesEarlyDepthStencil(entry.native.pixel) }));
			}
			return active;
		}
	}

	std::vector<std::string> GetActiveShaders()
	{
		return { std::from_range, ActiveVariants() | std::views::keys };
	}

	std::string GetBlockedShader()
	{
		auto& service = GetService();
		std::scoped_lock lock(service.nativeVariantMutex);
		return service.blockedVariant ? DescribeVariant(*service.blockedVariant) : std::string{};
	}

	void BlockShader(const std::string& a_name)
	{
		auto active = ActiveVariants();
		const auto found = active.extract(a_name);
		auto& service = GetService();
		std::scoped_lock lock(service.nativeVariantMutex);
		service.blockedVariant = found ? std::optional{ found.mapped() } : std::nullopt;
		service.bindingEpoch.fetch_add(1, std::memory_order_release);
	}
}
