#include "Render/PrepassExtraTargets.h"

#include "Log.h"
#include "LogThrottle.h"
#include "Render/DerivedBlendStates.h"
#include "Render/Engine.h"
#include "Render/FrameBindings.h"
#include "Render/RenderHooks.h"
#include "Render/RuntimeCallback.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderObservers.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSBuffer.h"

#include <d3d11.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cs::engine
{
	namespace
	{
		auto* L = cs::log::Get("cs.render.prepassextratargets");

		constexpr std::size_t kTerrainWritePhases = 2;

		struct PrepassExtraWrite
		{
			bool blend = false;  // lerp by source alpha; otherwise replace
			std::uint8_t mask = 0;
		};

		// A target the deferred prepass writes beside the G-buffer.
		struct PrepassExtraTarget
		{
			std::string name;                          // debug-name prefix
			std::uint32_t rtvSlot = 0;                 // SV_Target index, past the engine's six
			DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;  // screen-sized, render target and SRV
			std::array<float, 4> clear{};
			std::uint32_t publishSlot = 0;  // SRV slot bound after the prepass
			bool (*active)() = nullptr;     // evaluated once per prepass start
			std::array<PrepassExtraWrite, kTerrainWritePhases> terrain{};
			// Mirrors separate R8 targets, which wrote only where R was written.
			std::uint8_t nativeRCoupled = 0;
			// Channels that follow RT3's full color write, masked otherwise.
			std::uint8_t materialMask = 0;
			// Channels a blended draw also leaves alone while kGroundContact is claimed.
			std::uint8_t contactMask = 0;
		};

		using PrepassExtraTargetId = std::size_t;

		struct Entry
		{
			PrepassExtraTarget target;
			std::unique_ptr<cs::buffer::Texture2D> texture;
			bool ready = false;
		};

		constexpr std::size_t kMaxRenderTargets = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
		// Runs after the shared substrate resets the frame's bindings.
		constexpr auto kBeginPriority = static_cast<HookPriority>(101);

		// Entries are added only during Load, before rendering.
		std::vector<Entry> g_entries;
		bool g_hooked = false;
		std::uint64_t g_bindEpoch = UINT64_MAX;
		std::atomic_bool g_open{ false };

		constexpr std::uint8_t kRedMask = D3D11_COLOR_WRITE_ENABLE_RED;
		constexpr std::uint8_t kGreenMask = D3D11_COLOR_WRITE_ENABLE_GREEN;
		constexpr std::uint8_t kBlueMask = D3D11_COLOR_WRITE_ENABLE_BLUE;
		constexpr std::uint8_t kAlphaMask = D3D11_COLOR_WRITE_ENABLE_ALPHA;
		constexpr std::uint8_t kColorMask = kRedMask | kGreenMask | kBlueMask;
		// RT3 holds roughness and class; material channels follow it.
		constexpr std::size_t kMaterialHolderSlot = 3;
		// MRT2 alpha is the water film on opaque hair.
		constexpr std::size_t kHairFilmSlot = 2;
		// MRT4 alpha is 1 - vertexAO, which hair cannot carry.
		constexpr std::size_t kVertexAOSlot = 4;
		// Policy bit beside the phase: mask the kept alphas for a hair blend.
		constexpr std::uint32_t kHairPolicy = 1u << 8;
		// Policy bit beside the phase: MRT3 alpha takes the claimed class.
		constexpr std::uint32_t kClassPolicy = 1u << 9;
		// Policy bit beside the phase: a hair blend clears the class.
		constexpr std::uint32_t kClearClassPolicy = 1u << 10;
		// Policy bit beside the phase: blended draws keep the ground mark.
		constexpr std::uint32_t kContactPolicy = 1u << 11;
		constexpr std::uint32_t kPhasePolicyMask = kHairPolicy - 1;

		struct Claim
		{
			Feature* owner = nullptr;
			std::function<bool()> active;
			// Its pixels carry extra MRT3 classes, which no blend may fake.
			bool tagsClass = false;
		};

		// One channel's claims; any live one keeps it active for the frame.
		struct Claims
		{
			std::vector<Claim> list;
			bool activeThisFrame = false;
			bool tagsThisFrame = false;

			// Each claim runs alone so one failing owner spares the others.
			bool Evaluate(const char* a_name)
			{
				activeThisFrame = tagsThisFrame = false;
				for (auto& claim : list) {
					cs::render::RunRenderCallback(claim.owner, a_name, [&] {
						const bool active = claim.active();
						activeThisFrame |= active;
						tagsThisFrame |= active && claim.tagsClass;
					});
				}
				return activeThisFrame;
			}
		};

		std::array<Claims, static_cast<std::size_t>(PrepassAuxChannel::kCount)> g_auxClaims;
		Claims g_recordClaims;
		std::optional<PrepassExtraTargetId> g_auxTarget;
		std::optional<PrepassExtraTargetId> g_recordTarget;
		// Bit per G-buffer slot whose alpha a hair blend leaves alone.
		std::uint32_t g_hairKeptAlpha = 0;

		// Render thread only.
		PrepassExtraWritePhase g_phase = PrepassExtraWritePhase::kNative;
		PrepassExtraWritePhase g_phaseBeforeDecals = PrepassExtraWritePhase::kNative;
		std::uint8_t g_blendedClass = 0;
		render::DerivedBlendStateCache g_blend{ "PrepassExtraTargets/Blend" };
		std::atomic<std::uint64_t> g_finalizedDraws{ 0 };
		std::atomic<std::uint64_t> g_derivedBinds{ 0 };
		std::atomic<std::uint64_t> g_derivedSeenAsSource{ 0 };
		std::atomic<std::uint64_t> g_unscopedSkips{ 0 };
		std::atomic<std::uint64_t> g_nullBlendDraws{ 0 };
		std::atomic<std::uint64_t> g_blendedClassBinds{ 0 };

		void Publish(ID3D11DeviceContext* a_context, const Entry& a_entry, ID3D11ShaderResourceView* a_view)
		{
			for (const auto stage : { ShaderStage::kPixel, ShaderStage::kCompute })
				BindFrameShaderResources(a_context, stage, a_entry.target.publishSlot, 1, &a_view);
		}

		constexpr std::array<const char*, 4> kPhaseNames{ "native", "terrain-color", "terrain-data", "decal" };

		bool EnsureTexture(Entry& a_entry, const RE::BSGraphics::State& a_graphics)
		{
			auto& texture = a_entry.texture;
			if (texture && texture->desc.Width == a_graphics.screenWidth && texture->desc.Height == a_graphics.screenHeight)
				return true;
			const auto& name = a_entry.target.name;
			try {
				texture = cs::buffer::CreateRenderSizeTexture(
					a_graphics.screenWidth, a_graphics.screenHeight, a_entry.target.format,
					D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, name);
				return true;
			} catch (const std::exception& e) {
				CS_LOG_EVERY_MS(L, 2000, spdlog::level::warn, "Prepass target {} unavailable: {}", name, e.what());
			} catch (...) {
				CS_LOG_EVERY_MS(L, 2000, spdlog::level::warn, "Prepass target {} unavailable.", name);
			}
			return false;
		}

		// The pass renders into the targets, so no stage may still sample them.
		void UnpublishTargets(ID3D11DeviceContext* a_context)
		{
			for (const auto& entry : g_entries)
				Publish(a_context, entry, nullptr);
		}

		void BeginPrepass()
		{
			g_open.store(true, std::memory_order_relaxed);
			for (auto& entry : g_entries)
				entry.ready = false;
			auto* context = GetImmediateContext();
			if (!context)
				return;
			UnpublishTargets(context);
			const auto* graphics = GetGraphicsState();
			if (!graphics)
				return;
			for (auto& entry : g_entries) {
				if (!entry.target.active() || !EnsureTexture(entry, *graphics))
					continue;
				context->ClearRenderTargetView(entry.texture->rtv.get(), entry.target.clear.data());
				entry.ready = true;
			}
		}

		bool ClassTagsReady() noexcept
		{
			return g_recordClaims.tagsThisFrame && g_entries[*g_recordTarget].ready;
		}

		std::uint32_t ReadyRenderTargetCount() noexcept
		{
			std::uint32_t count = 0;
			for (const auto& entry : g_entries) {
				if (entry.ready)
					count = (std::max)(count, entry.target.rtvSlot + 1);
			}
			return count;
		}

		// Lets a_rebind edit the bound set for ready targets; one OMSet if any changed.
		template <class Rebind>
		void RebindReadyTargets(ID3D11DeviceContext* a_context, std::uint32_t a_count, Rebind&& a_rebind)
		{
			std::array<ID3D11RenderTargetView*, kMaxRenderTargets> targets{};
			winrt::com_ptr<ID3D11DepthStencilView> depth;
			a_context->OMGetRenderTargets(a_count, targets.data(), depth.put());
			auto next = targets;
			bool changed = false;
			for (const auto& entry : g_entries) {
				if (entry.ready)
					changed |= a_rebind(entry, next[entry.target.rtvSlot]);
			}
			if (changed)
				a_context->OMSetRenderTargets(a_count, next.data(), depth.get());
			for (auto* target : targets) {
				if (target)
					target->Release();
			}
		}

		void BindTargets(ID3D11DeviceContext* a_context)
		{
			// Only an engine output commit or plugin work can unbind a target.
			const auto epoch = GetFrameBindingEpoch();
			const auto count = ReadyRenderTargetCount();
			if (count == 0 || epoch == g_bindEpoch)
				return;
			g_bindEpoch = epoch;
			// FO4: extra slots follow the engine's six G-buffer targets, left as bound.
			RebindReadyTargets(a_context, count, [](const Entry& a_entry, ID3D11RenderTargetView*& a_slot) {
				auto* const rtv = a_entry.texture->rtv.get();
				const bool changed = a_slot != rtv;
				a_slot = rtv;
				return changed;
			});
		}

		using TargetBlend = D3D11_RENDER_TARGET_BLEND_DESC;

		bool SameBlend(const TargetBlend& a_left, const TargetBlend& a_right) noexcept
		{
			return a_left.BlendEnable == a_right.BlendEnable && a_left.SrcBlend == a_right.SrcBlend &&
			       a_left.DestBlend == a_right.DestBlend && a_left.BlendOp == a_right.BlendOp &&
			       a_left.SrcBlendAlpha == a_right.SrcBlendAlpha && a_left.DestBlendAlpha == a_right.DestBlendAlpha &&
			       a_left.BlendOpAlpha == a_right.BlendOpAlpha && a_left.RenderTargetWriteMask == a_right.RenderTargetWriteMask;
		}

		bool SameEquation(TargetBlend a_left, const TargetBlend& a_right) noexcept
		{
			a_left.RenderTargetWriteMask = a_right.RenderTargetWriteMask;
			return SameBlend(a_left, a_right);
		}

		// Replace, or the source-alpha lerp the engine uses for coverage.
		bool WritesMaterial(const TargetBlend& a_holder) noexcept
		{
			const bool color = (a_holder.RenderTargetWriteMask & kColorMask) == kColorMask;
			const bool coverage = a_holder.SrcBlend == D3D11_BLEND_SRC_ALPHA && a_holder.DestBlend == D3D11_BLEND_INV_SRC_ALPHA && a_holder.BlendOp == D3D11_BLEND_OP_ADD;
			return color && (!a_holder.BlendEnable || coverage);
		}

		// The derived state takes MRT3 alpha from the blend factor.
		bool WritesClass(ID3D11BlendState* a_state) noexcept
		{
			D3D11_BLEND_DESC desc{};
			a_state->GetDesc(&desc);
			return desc.IndependentBlendEnable && desc.RenderTarget[kMaterialHolderSlot].SrcBlendAlpha == D3D11_BLEND_BLEND_FACTOR;
		}

		std::optional<D3D11_BLEND_DESC> DeriveBlend(D3D11_BLEND_DESC a_desc, PrepassExtraWritePhase a_phase, bool a_hair, bool a_class, bool a_clearClass, bool a_contact)
		{
			const auto expand = [&a_desc] {
				if (a_desc.IndependentBlendEnable)
					return;
				for (std::size_t slot = 1; slot < kMaxRenderTargets; ++slot)
					a_desc.RenderTarget[slot] = a_desc.RenderTarget[0];
				a_desc.IndependentBlendEnable = TRUE;
			};
			if (a_phase == PrepassExtraWritePhase::kNative || a_phase == PrepassExtraWritePhase::kDecal) {
				// Decals write material channels only; R and G keep the surface's.
				const bool decal = a_phase == PrepassExtraWritePhase::kDecal;
				bool changed = false;
				const auto source = a_desc;
				const auto effective = [&source](std::size_t a_slot) -> const TargetBlend& {
					return source.IndependentBlendEnable ? source.RenderTarget[a_slot] : source.RenderTarget[0];
				};
				const auto& holder = effective(kMaterialHolderSlot);
				for (const auto& entry : g_entries) {
					const auto coupled = decal ? std::uint8_t{ 0 } : entry.target.nativeRCoupled;
					const auto material = entry.target.materialMask;
					if (!coupled && !material && !decal)
						continue;
					const auto& base = effective(entry.target.rtvSlot);
					auto wanted = base;
					auto mask = decal ? std::uint8_t{ 0 } : static_cast<std::uint8_t>(base.RenderTargetWriteMask);
					mask = static_cast<std::uint8_t>((mask & kRedMask) ? mask | coupled : mask & ~coupled);
					if (material) {
						// A channel pair shares one equation; a coupled write wins.
						const bool follows = WritesMaterial(holder) && (!(mask & coupled) || SameEquation(base, holder));
						if (follows) {
							wanted = holder;
							mask |= material;
						} else {
							mask &= static_cast<std::uint8_t>(~material);
						}
					}
					// Blended draws keep the alpha beneath; it holds data, not color.
					if (wanted.BlendEnable)
						mask &= static_cast<std::uint8_t>(~(kAlphaMask | (a_contact ? entry.target.contactMask : 0)));
					wanted.RenderTargetWriteMask = mask;
					if (SameBlend(wanted, base))
						continue;
					expand();
					a_desc.RenderTarget[entry.target.rtvSlot] = wanted;
					changed = true;
				}
				// Stock blends its factor into these alphas; hair keeps the value beneath.
				for (const auto slot : { kHairFilmSlot, kVertexAOSlot }) {
					if (!a_hair || !(g_hairKeptAlpha & (1u << slot)) || !(effective(slot).RenderTargetWriteMask & kAlphaMask))
						continue;
					expand();
					a_desc.RenderTarget[slot].RenderTargetWriteMask &= static_cast<std::uint8_t>(~kAlphaMask);
					changed = true;
				}
				// Shader alpha is 0 or 1, so the class lands whole or not at all.
				if (a_class && holder.BlendEnable && WritesMaterial(holder)) {
					expand();
					auto& classTarget = a_desc.RenderTarget[kMaterialHolderSlot];
					classTarget.SrcBlendAlpha = D3D11_BLEND_BLEND_FACTOR;
					classTarget.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
					classTarget.BlendOpAlpha = D3D11_BLEND_OP_ADD;
					classTarget.RenderTargetWriteMask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
					changed = true;
				} else if (a_clearClass && holder.BlendEnable && (holder.RenderTargetWriteMask & kAlphaMask)) {
					// Stock lerps the class through every tag; no reader tests 0.
					expand();
					auto& classTarget = a_desc.RenderTarget[kMaterialHolderSlot];
					classTarget.SrcBlendAlpha = D3D11_BLEND_ZERO;
					classTarget.DestBlendAlpha = D3D11_BLEND_ZERO;
					classTarget.BlendOpAlpha = D3D11_BLEND_OP_ADD;
					changed = true;
				}
				return changed ? std::optional{ a_desc } : std::nullopt;
			}
			expand();
			const auto phase = static_cast<std::size_t>(a_phase) - 1;
			for (const auto& entry : g_entries) {
				const auto write = entry.target.terrain[phase];
				a_desc.RenderTarget[entry.target.rtvSlot] = {
					.BlendEnable = write.blend,
					.SrcBlend = D3D11_BLEND_SRC_ALPHA,
					.DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
					.BlendOp = D3D11_BLEND_OP_ADD,
					.SrcBlendAlpha = D3D11_BLEND_ONE,
					.DestBlendAlpha = D3D11_BLEND_ZERO,
					.BlendOpAlpha = D3D11_BLEND_OP_ADD,
					.RenderTargetWriteMask = write.mask
				};
			}
			return a_desc;
		}

		void BindBlend(ID3D11DeviceContext* a_context, ShaderInjectionTarget a_target, bool a_hair)
		{
			ID3D11BlendState* raw = nullptr;
			FLOAT factor[4]{};
			UINT sampleMask = 0;
			a_context->OMGetBlendState(&raw, factor, &sampleMask);
			winrt::com_ptr<ID3D11BlendState> bound;
			bound.attach(raw);
			if (!bound) {
				g_nullBlendDraws.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			if (g_blend.IsDerived(bound.get())) {
				g_derivedSeenAsSource.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			const auto phase = g_phase;
			// Only a variant with the PBR branch writes the stochastic coverage.
			const bool classPhase = phase == PrepassExtraWritePhase::kNative || phase == PrepassExtraWritePhase::kDecal;
			const bool claimed = g_blendedClass != 0 && classPhase && ActiveShaderInjectionVariantBinds(a_target, render::kTruePBRRecordTableSlot);
			const bool clearClass = a_hair && ClassTagsReady();
			const bool contact = g_auxClaims[static_cast<std::size_t>(PrepassAuxChannel::kGroundContact)].activeThisFrame;
			const auto policy = static_cast<std::uint32_t>(phase) | (a_hair ? kHairPolicy : 0) | (claimed ? kClassPolicy : 0) | (clearClass ? kClearClassPolicy : 0) | (contact ? kContactPolicy : 0);
			auto* const target = g_blend.Resolve(bound.get(), policy, [phase, a_hair, claimed, clearClass, contact](const D3D11_BLEND_DESC& a_desc) {
				return DeriveBlend(a_desc, phase, a_hair, claimed, clearClass, contact);
			});
			if (target == bound.get())
				return;
			if (!CaptureShaderInjectionBlendState(a_context)) {
				g_unscopedSkips.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			if (claimed && WritesClass(target)) {
				factor[3] = g_blendedClass / 255.0f;
				g_blendedClassBinds.fetch_add(1, std::memory_order_relaxed);
			}
			a_context->OMSetBlendState(target, factor, sampleMask);
			g_derivedBinds.fetch_add(1, std::memory_order_relaxed);
		}

		bool IsHairBlend() noexcept
		{
			constexpr auto kTarget = ShaderInjectionTarget::kDeferredPrepass;
			return g_phase == PrepassExtraWritePhase::kNative &&
			       ActiveShaderInjectionVariantHasDefine(kTarget, "BLEND") &&
			       ActiveShaderInjectionVariantHasDefine(kTarget, "HAIR");
		}

		// Runs last so no contribution can overwrite the target writes.
		void FinalizeTargets(ID3D11DeviceContext* a_context)
		{
			// Local map draws bind targets of another size.
			const bool targets = PrepassTargetsOpen() && ReadyRenderTargetCount() != 0;
			// The define is compile-time, so a disabled feature still needs the mask.
			const bool hair = (g_hairKeptAlpha || ClassTagsReady()) && IsHairBlend();
			if (!targets && !hair)
				return;
			if (targets)
				BindTargets(a_context);
			g_finalizedDraws.fetch_add(1, std::memory_order_relaxed);
			BindBlend(a_context, ShaderInjectionTarget::kDeferredPrepass, hair);
		}

		void ReleaseTargets(ID3D11DeviceContext* a_context, std::uint32_t a_count)
		{
			if (g_bindEpoch == UINT64_MAX)
				return;
			RebindReadyTargets(a_context, a_count, [](const Entry& a_entry, ID3D11RenderTargetView*& a_slot) {
				const bool changed = a_slot == a_entry.texture->rtv.get();
				if (changed)
					a_slot = nullptr;
				return changed;
			});
			// Nothing engine-side marks the unbind, so the next bind must not skip.
			g_bindEpoch = UINT64_MAX;
		}

		// Only a decal root with the PBR branch declares the extra outputs.
		void FinalizeDecalTargets(ID3D11DeviceContext* a_context)
		{
			const auto count = ReadyRenderTargetCount();
			if (g_phase != PrepassExtraWritePhase::kDecal || count == 0)
				return;
			constexpr auto kTarget = ShaderInjectionTarget::kBsdfComposite;
			if (!ActiveShaderInjectionVariantBinds(kTarget, render::kTruePBRDecalDrawSlot)) {
				ReleaseTargets(a_context, count);
				return;
			}
			BindTargets(a_context);
			g_finalizedDraws.fetch_add(1, std::memory_order_relaxed);
			BindBlend(a_context, kTarget, false);
		}

		void PublishTargets()
		{
			g_open.store(false, std::memory_order_relaxed);
			auto* context = GetImmediateContext();
			const auto count = ReadyRenderTargetCount();
			if (!context || count == 0)
				return;
			ReleaseTargets(context, count);
			for (const auto& entry : g_entries) {
				if (entry.ready)
					Publish(context, entry, entry.texture->srv.get());
			}
		}
	}

	namespace
	{
		void ClearBlendedClass(RE::BSShader*, RE::BSRenderPass*) noexcept
		{
			g_blendedClass = 0;
		}

		void BeginDecals()
		{
			if (auto* context = GetImmediateContext())
				UnpublishTargets(context);
			g_phaseBeforeDecals = std::exchange(g_phase, PrepassExtraWritePhase::kDecal);
		}

		// A decal claim lives in its group's draw; the pass end clears it.
		void EndDecals()
		{
			g_blendedClass = 0;
			g_phase = g_phaseBeforeDecals;
			PublishTargets();
		}

		bool EnsureHooked()
		{
			if (!g_hooked) {
				g_hooked = RegisterPreDeferredPrePass(&BeginPrepass, kBeginPriority) &&
				           RegisterPostDeferredPrePass(&PublishTargets) &&
				           RegisterPreInterfacePrepass(&BeginPrepass, kBeginPriority) &&
				           RegisterPostInterfacePrepass(&PublishTargets) &&
				           RegisterPreDeferredDecals(&BeginDecals) &&
				           RegisterPostDeferredDecals(&EndDecals) &&
				           RegisterShaderInjectionFinalizer(ShaderInjectionTarget::kDeferredPrepass, &FinalizeTargets) &&
				           RegisterShaderInjectionFinalizer(ShaderInjectionTarget::kBsdfComposite, &FinalizeDecalTargets);
				if (g_hooked)
					ObserveShaderGeometry(ShaderInjectionTarget::kDeferredPrepass, { nullptr, &ClearBlendedClass });
			}
			return g_hooked;
		}

		bool KeepAlphaUnderHair(std::size_t a_slot)
		{
			if (!EnsureHooked())
				return false;
			g_hairKeptAlpha |= 1u << a_slot;
			return true;
		}

		// The first claim adds the target.
		bool AddClaim(Claims& a_claims, Feature& a_owner, std::function<bool()> a_active, std::optional<PrepassExtraTargetId>& a_id, PrepassExtraTarget a_target, bool a_tagsClass = false)
		{
			if (!a_active || !EnsureHooked())
				return false;
			if (!a_id) {
				a_id = g_entries.size();
				g_entries.push_back({ .target = std::move(a_target) });
			}
			a_claims.list.push_back({ &a_owner, std::move(a_active), a_tagsClass });
			return true;
		}

		bool EvaluateAuxClaims()
		{
			bool any = false;
			for (auto& claims : g_auxClaims)
				any |= claims.Evaluate("PrepassAuxChannel");
			return any;
		}

		bool EvaluateRecordClaims()
		{
			return g_recordClaims.Evaluate("PrepassRecordTarget");
		}

		ID3D11ShaderResourceView* ReadyView(const std::optional<PrepassExtraTargetId>& a_id, const Claims& a_claims) noexcept
		{
			return a_id && a_claims.activeThisFrame && g_entries[*a_id].ready ? g_entries[*a_id].texture->srv.get() : nullptr;
		}
	}

	bool PrepassTargetsOpen() noexcept
	{
		return g_open.load(std::memory_order_relaxed);
	}

	bool RegisterPrepassAuxChannel(Feature& a_owner, PrepassAuxChannel a_channel, std::function<bool()> a_active)
	{
		return AddClaim(g_auxClaims[static_cast<std::size_t>(a_channel)], a_owner, std::move(a_active), g_auxTarget,
			{ .name = "PrepassExtraTargets/Aux",
				.rtvSlot = render::kPrepassAuxTargetSlot,
				.format = DXGI_FORMAT_R8G8B8A8_UNORM,
				.clear = { 1, 0, 1, 0 },
				.publishSlot = render::kPrepassAuxSlot,
				.active = &EvaluateAuxClaims,
				// Terrain owns every channel where it wins.
				.terrain = { PrepassExtraWrite{}, PrepassExtraWrite{ .mask = kColorMask | kAlphaMask } },
				.nativeRCoupled = kRedMask | kGreenMask,
				.materialMask = kBlueMask | kAlphaMask,
				.contactMask = kGreenMask });
	}

	bool RegisterPrepassRecordTarget(Feature& a_owner, std::function<bool()> a_active, bool a_tagsClass)
	{
		return AddClaim(g_recordClaims, a_owner, std::move(a_active), g_recordTarget,
			{ .name = "PrepassExtraTargets/Record",
				.rtvSlot = render::kPrepassRecordTargetSlot,
				.format = DXGI_FORMAT_R16G16B16A16_UNORM,
				.clear = { 0.04f, 0.04f, 0.04f, 0.0f },
				.publishSlot = render::kPrepassRecordSlot,
				.active = &EvaluateRecordClaims,
				// Terrain fades neutral F0 like color, and owns alpha where it wins.
				.terrain = { PrepassExtraWrite{ .blend = true, .mask = kColorMask }, PrepassExtraWrite{ .mask = kAlphaMask } },
				.materialMask = kColorMask | kAlphaMask },
			a_tagsClass);
	}

	bool RegisterPrepassVertexAO()
	{
		return KeepAlphaUnderHair(kVertexAOSlot);
	}

	bool RegisterPrepassHairFilm()
	{
		return KeepAlphaUnderHair(kHairFilmSlot);
	}

	ID3D11ShaderResourceView* GetPrepassAuxSRV(PrepassAuxChannel a_channel) noexcept
	{
		return ReadyView(g_auxTarget, g_auxClaims[static_cast<std::size_t>(a_channel)]);
	}

	ID3D11ShaderResourceView* GetPrepassRecordSRV() noexcept
	{
		return ReadyView(g_recordTarget, g_recordClaims);
	}

	ScopedPrepassExtraWritePhase::ScopedPrepassExtraWritePhase(PrepassExtraWritePhase a_phase) noexcept :
		_previous(std::exchange(g_phase, a_phase))
	{}

	ScopedPrepassExtraWritePhase::~ScopedPrepassExtraWritePhase() noexcept
	{
		g_phase = _previous;
	}

	void SetPrepassBlendedClass(std::uint8_t a_class) noexcept
	{
		g_blendedClass = a_class;
	}

	void WritePrepassExtraTargetTelemetry(telemetry::Sink& a_sink)
	{
		auto census = g_blend.TakeCensus();
		std::ranges::sort(census, [](const auto& a_left, const auto& a_right) { return a_left.uses > a_right.uses; });
		a_sink
			.Field("finalized_draws", g_finalizedDraws.load(std::memory_order_relaxed))
			.Field("derived_binds", g_derivedBinds.load(std::memory_order_relaxed))
			.Field("derived_seen_as_source", g_derivedSeenAsSource.load(std::memory_order_relaxed))
			.Field("unscoped_skips", g_unscopedSkips.load(std::memory_order_relaxed))
			.Field("null_blend_draws", g_nullBlendDraws.load(std::memory_order_relaxed))
			.Field("blended_class_binds", g_blendedClassBinds.load(std::memory_order_relaxed))
			.Field("cache_entries", census.size());
		std::size_t index = 0;
		for (const auto& entry : census) {
			a_sink.Field(std::format("state_{}", index++), std::format("phase={} hair={} class={} clear_class={} contact={} derived={} uses={} {}", kPhaseNames[entry.policy & kPhasePolicyMask], (entry.policy & kHairPolicy) != 0, (entry.policy & kClassPolicy) != 0, (entry.policy & kClearClassPolicy) != 0, (entry.policy & kContactPolicy) != 0, entry.derived, entry.uses, entry.description));
		}
	}
}
