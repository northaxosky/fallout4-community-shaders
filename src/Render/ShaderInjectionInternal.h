#pragma once

#include "Log.h"
#include "Render/CinematicPass.h"
#include "Render/ShaderFamilyDescriptor.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderVariantCompilation.h"
#include "Utils/ShaderInclude.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// Shared state of the ShaderInjection*.cpp translation units.
namespace cs::engine::injection
{
	inline constexpr auto& kTargets = kShaderInjectionTargets;

	// Sampled once per frame; counters are skipped unless telemetry is on.
	inline std::atomic<bool> g_collectMetrics{ false };

	template <class Counter>
	void Tally(Counter& a_counter, std::uint64_t a_amount = 1) noexcept
	{
		if (!g_collectMetrics.load(std::memory_order_relaxed))
			return;
		if constexpr (requires { a_counter.fetch_add(a_amount, std::memory_order_relaxed); })
			a_counter.fetch_add(a_amount, std::memory_order_relaxed);
		else
			a_counter += a_amount;
	}

	enum class Lifecycle : std::uint8_t
	{
		kCollecting,
		kFrozen,
		kPublished
	};

	struct TargetRuntimeState
	{
		std::atomic<std::size_t> contributors{ 0 };
		std::atomic<std::uint64_t> computeBindCalls{ 0 };
		std::atomic<std::uint64_t> matches{ 0 };
		std::atomic<std::uint64_t> substitutions{ 0 };
		std::atomic<std::uint64_t> passthroughCompileFail{ 0 };
		std::atomic<std::uint64_t> passthroughNotReady{ 0 };
		std::atomic<std::uint64_t> dispatches{ 0 };
		std::atomic<std::uint64_t> draws{ 0 };
		// Counted regardless of telemetry; TruePBR reads it.
		std::atomic<std::uint64_t> frameNativeDraws{ 0 };
		std::string publicationError;
	};

	struct FrozenTarget
	{
		const ShaderInjectionTargetMetadata* metadata = nullptr;
		std::vector<ShaderReplacementRegistration> contributions;
		struct Bind
		{
			ShaderStageMask stages = 0;
			ShaderInjectionBindCallback callback;
			Feature* owner = nullptr;
			bool whileDisabled = false;
		};
		std::vector<Bind> binds;
		std::size_t contributors = 0;
	};

	struct PublishedTarget
	{
		ShaderInjectionTarget id = ShaderInjectionTarget::kCount;
		ShaderStageMask contributedStages = 0;
		std::vector<FrozenTarget::Bind> binds;
		std::vector<ShaderReplacementRegistration> contributions;
	};

	struct PublishedPlan
	{
		std::shared_ptr<ShaderVariantCompilationCache>
			compilationCache;
		winrt::com_ptr<ID3D11Device> device;
		GameRuntime runtime = GameRuntime::kAE;
		std::vector<PublishedTarget> targets;
	};

	struct NativeShaderFamilyContext
	{
		ShaderInjectionTarget target = ShaderInjectionTarget::kCount;
		std::string nativeName;
		std::string nativeClassName;
		std::string nativeSourceGroup;
		ShaderInjectionDefines nativeMacros;

		bool operator==(const NativeShaderFamilyContext&) const = default;
	};

	// Owns the strings that ShaderFamilyDescriptor views.
	struct NativeVariantKey
	{
		NativeShaderFamilyContext family;
		ShaderStage stage = ShaderStage::kPixel;
		std::uint32_t descriptor = 0;
		bool forceEarlyDepthStencil = false;
		// Compiled in on top of the contributions; null for the shared variant.
		const ScopedShaderDefine* scoped = nullptr;

		static NativeVariantKey From(const ShaderFamilyDescriptor& a_descriptor)
		{
			return { .family = { .target = a_descriptor.target,
						 .nativeName = std::string(a_descriptor.nativeName),
						 .nativeClassName = std::string(a_descriptor.nativeClassName),
						 .nativeSourceGroup = std::string(a_descriptor.nativeSourceGroup),
						 .nativeMacros = a_descriptor.nativeMacros },
				.stage = a_descriptor.stage,
				.descriptor = a_descriptor.descriptor,
				.forceEarlyDepthStencil = a_descriptor.forceEarlyDepthStencil };
		}

		ShaderFamilyDescriptor View() const
		{
			return { .target = family.target,
				.stage = stage,
				.descriptor = descriptor,
				.nativeName = family.nativeName,
				.nativeClassName = family.nativeClassName,
				.nativeSourceGroup = family.nativeSourceGroup,
				.forceEarlyDepthStencil = forceEarlyDepthStencil,
				.nativeMacros = family.nativeMacros };
		}

		bool operator==(const NativeVariantKey&) const = default;
	};

	struct NativeVariantKeyHash
	{
		std::size_t operator()(const NativeVariantKey& a_key) const noexcept
		{
			const auto& family = a_key.family;
			auto value = static_cast<std::size_t>(family.target);
			value = value * 131U + static_cast<std::size_t>(a_key.stage);
			value = value * 131U + a_key.descriptor;
			value = value * 131U + std::hash<std::string>{}(family.nativeName);
			value = value * 131U + std::hash<std::string>{}(family.nativeClassName);
			value = value * 131U + std::hash<std::string>{}(family.nativeSourceGroup);
			value = value * 131U + a_key.forceEarlyDepthStencil;
			value = value * 131U + std::hash<const void*>{}(a_key.scoped);
			for (const auto& [name, macroValue] : family.nativeMacros) {
				value = value * 131U + std::hash<std::string>{}(name);
				value = value * 131U + std::hash<std::string>{}(macroValue);
			}
			return value;
		}
	};

	inline bool ScopedDefineReaches(const ScopedShaderDefine& a_define, const NativeVariantKey& a_key)
	{
		return a_define.target == a_key.family.target && a_define.stage == a_key.stage &&
		       a_define.source == ResolveShaderSourceName(a_key.View());
	}

	// A scoped variant compiles only beside its owner's contribution.
	inline bool ScopedDefinePublished(const PublishedTarget& a_target, const NativeVariantKey& a_key)
	{
		return !a_key.scoped || std::ranges::any_of(a_target.contributions, [&](const auto& a_contribution) {
			return a_contribution.feature && a_contribution.feature->IsLoaded() &&
			       a_contribution.feature->GetShaderDefineDeclaration() == a_key.scoped->owner;
		});
	}

	// A native wrapper copy that points at a replacement shader.
	struct NativeReplacementWrapper
	{
		std::unique_ptr<std::byte[]> storage;
		winrt::com_ptr<ID3D11DeviceChild> shader;
	};

	struct NativeVariant
	{
		mutable std::mutex mutex;
		std::shared_ptr<ShaderVariantCompilationHandle> compilation;
		// Keyed by native wrapper; freed only when the variant retires.
		std::unordered_map<const void*, NativeReplacementWrapper> wrappers;
		ShaderInjectionDefines effectiveDefines;
		ShaderInjectionTarget target = ShaderInjectionTarget::kCount;
		ShaderStage stage = ShaderStage::kPixel;
		std::atomic<bool> failureObserved{ false };
		std::atomic<bool> pendingObserved{ false };
		// Published after preparation stores its final compilation (or none).
		std::atomic<bool> settled{ false };
		util::AtomicShaderResourceUse samplers;
		// Render thread: PS sampler slots its last engine-flush dispatch bound.
		std::uint16_t samplerRequests = 0;
	};

	struct Service
	{
		Service()
		{
			for (auto& target : baselineOwnership)
				target.store(true, std::memory_order_relaxed);
		}

		std::mutex mutex;
		Lifecycle lifecycle = Lifecycle::kCollecting;
		std::atomic_bool enabled = true;
		GameRuntime gameRuntime = GameRuntime::kAE;
		std::array<std::atomic_bool,
			static_cast<std::size_t>(ShaderInjectionTarget::kCount)>
			baselineOwnership{};
		std::vector<ShaderReplacementRegistration> registrations;
		// Written only while collecting, before any draw.
		std::array<std::vector<ShaderInjectionBindCallback>,
			static_cast<std::size_t>(ShaderInjectionTarget::kCount)>
			finalizers;
		std::array<TargetRuntimeState,
			static_cast<std::size_t>(ShaderInjectionTarget::kCount)>
			runtime;
		std::atomic<std::shared_ptr<const PublishedPlan>> published;
		std::mutex nativeVariantMutex;
		std::unordered_map<std::string, bool> shaderSourceAvailability;
		std::unordered_map<NativeVariantKey, std::shared_ptr<NativeVariant>,
			NativeVariantKeyHash>
			nativeVariants;
		// Debug: this variant stays stock inside its owned family.
		std::optional<NativeVariantKey> blockedVariant;
		std::array<bool,
			static_cast<std::size_t>(ShaderInjectionTarget::kCount)>
			unsupportedNativeVariantReported{};
		// Interned per BSShader so binding misses do not rebuild family strings.
		std::unordered_map<const RE::BSShader*, std::shared_ptr<const NativeShaderFamilyContext>>
			shaderFamilies;
		struct NativeShaderMetadata
		{
			bool forceEarlyDepthStencil = false;
		};
		std::unordered_map<ID3D11DeviceChild*, NativeShaderMetadata>
			nativeShaderMetadata;
		std::unordered_map<ID3D11ComputeShader*, NativeVariantKey>
			nativeComputeOwners;
		// Dropped variants the engine may still reference until the next boundary.
		std::vector<std::shared_ptr<NativeVariant>> retiredVariants;
		// Bumped on publish, define invalidation and shader reload.
		std::atomic<std::uint64_t> bindingEpoch{ 0 };
	};

	Service& GetService();

	constexpr std::size_t ToIndex(ShaderInjectionTarget a_target)
	{
		return static_cast<std::size_t>(a_target);
	}

	inline bool IsValidTarget(ShaderInjectionTarget a_target)
	{
		return ToIndex(a_target) < kTargets.size();
	}

	inline bool ShaderEnabled(ShaderInjectionTarget a_target)
	{
		auto& service = GetService();
		return IsValidTarget(a_target) &&
		       service.enabled.load(std::memory_order_relaxed) &&
		       service.baselineOwnership[ToIndex(a_target)].load(std::memory_order_relaxed);
	}

	constexpr ShaderStageMask SupportedStages(
		ShaderInjectionTarget a_target) noexcept
	{
		const auto* metadata = GetShaderInjectionTarget(a_target);
		return metadata ? metadata->supportedStages : 0;
	}

	inline const PublishedTarget* FindPublishedTarget(
		const PublishedPlan& a_plan,
		ShaderInjectionTarget a_target)
	{
		const auto target = std::ranges::find(
			a_plan.targets,
			a_target,
			&PublishedTarget::id);
		return target == a_plan.targets.end() ? nullptr : &*target;
	}

	// A compile a cached binding waits on before it can upgrade.
	struct PendingCompile
	{
		std::shared_ptr<NativeVariant> variant;
		std::shared_ptr<ShaderVariantCompilationHandle> handle;

		bool Done() const noexcept
		{
			return variant->settled.load(std::memory_order_acquire) &&
			       (!handle || handle->GetState() != ShaderVariantCompilationState::kPending);
		}
	};

	struct AcquireOutcome
	{
		std::shared_ptr<NativeVariant> variant;
		// Set while the result may still change.
		PendingCompile pending;
	};
	struct TonemapBinding
	{
		ShaderInjectionFeature* owner = nullptr;
		RE::BSGraphics::PixelShader* pixel = nullptr;
		TonemapBind bind = nullptr;
		TonemapReady ready = nullptr;
	};

	// First healthy, enabled mode wins. Cache both wrappers so a live toggle needs no recompile.
	using TonemapBindings = std::array<TonemapBinding, static_cast<std::size_t>(TonemapMode::kCount)>;
	std::unique_ptr<TonemapBindings> ResolveCinematicTonemap(const PublishedTarget& a_target, const NativeVariantKey& a_key,
		RE::BSGraphics::PixelShader* a_native);

	// The replacement whose injections are binding on this thread.
	inline thread_local const NativeVariant* t_activeVariant = nullptr;

	// Interned per BSShader; reload is the only event that changes it.
	std::shared_ptr<const NativeShaderFamilyContext> FindShaderFamily(RE::BSShader* a_shader);

	void RecordNativeComputeShader(NativeVariantKey a_key, ID3D11ComputeShader* a_shader, bool a_prequeue);

	// Instantiated for the vertex, pixel and compute wrappers.
	template <class TWrapper, class TD3DShader>
	TWrapper* AcquireNativeReplacementWrapper(
		const PublishedPlan& a_plan,
		const PublishedTarget& a_target,
		const NativeVariantKey& a_key,
		TWrapper* a_nativeWrapper,
		AcquireOutcome* a_outcome = nullptr);

	bool NativePixelForcesEarlyDepthStencil(const RE::BSGraphics::PixelShader* a_nativePixel) noexcept;

	void DispatchPublishedTarget(const PublishedTarget& a_target, ShaderStage a_stage, ID3D11DeviceContext* a_context) noexcept;

	// The last frame's draw metrics; empty unless telemetry is on.
	ShaderInjectionDrawMetrics CompletedDrawMetrics() noexcept;
}

namespace cs::engine
{
	struct CinematicTonemap
	{
		struct Program
		{
			winrt::com_ptr<ID3D11PixelShader> shader;
			std::shared_ptr<injection::NativeVariant> variant;
			TonemapBind bind = nullptr;
			TonemapReady ready = nullptr;
		};

		ShaderInjectionFeature* owner;
		TonemapMode mode;
		std::array<Program, static_cast<std::size_t>(CinematicPass::kCount)> programs;
		Program& Get(CinematicPass a_pass) noexcept { return programs[static_cast<std::size_t>(a_pass)]; }
	};
}
