#include "Render/ShaderInjection.h"

#include "Log.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjectionInternal.h"
#include "Render/SharedData.h"
#include "Settings/FeatureConfig.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>

namespace cs::engine
{
	using namespace injection;

	Service& injection::GetService()
	{
		static Service service;
		return service;
	}

	namespace
	{
		constexpr ShaderStageMask kValidShaderStages =
			ShaderStageBit(ShaderStage::kVertex) | ShaderStageBit(ShaderStage::kPixel) | ShaderStageBit(ShaderStage::kCompute);

		auto* L = cs::log::Get("cs.render.shaderinjection");

		void LogLateMutation(std::string_view a_operation)
		{
			L->warn("{} rejected after shader-injection freeze; restart required.", a_operation);
		}

		std::vector<FrozenTarget> FreezeTargets(
			const std::vector<ShaderReplacementRegistration>& a_registrations)
		{
			std::vector<FrozenTarget> frozen;
			frozen.reserve(kTargets.size());

			for (const auto& metadata : kTargets) {
				FrozenTarget target;
				target.metadata = &metadata;
				const auto targetIndex = ToIndex(metadata.id);

				for (std::size_t registrationIndex = 0;
					registrationIndex < a_registrations.size();
					++registrationIndex) {
					const auto& registration = a_registrations[registrationIndex];
					if (registration.targetId != metadata.id)
						continue;
					if (registration.feature && !registration.feature->IsLoaded()) {
						continue;
					}

					++target.contributors;
					target.contributions.push_back(registration);
					if (registration.bind) {
						target.binds.push_back({ registration.stages,
							registration.bind, registration.feature ? registration.feature->GetRuntimeOwner() : nullptr,
							registration.bindWhileDisabled });
					}
				}

				for (const auto& contribution : target.contributions) {
					const bool stageMatched =
						(contribution.stages & SupportedStages(metadata.id)) != 0;
					if (!stageMatched) {
						L->warn(
							"Contributor '{}' for '{}' targets no registered shader stages; defines ignored.",
							contribution.contributor.empty() ? "<unnamed>" : contribution.contributor,
							metadata.name);
					}
				}

				// Variants gather their own defines; this only reports conflicts early.
				std::string defineError;
				if (!GatherShaderInjectionDefines(
						metadata.id, SupportedStages(metadata.id), target.contributions, &defineError))
					L->error("Shader target '{}': {}", metadata.name, defineError);
				GetService().runtime[targetIndex].contributors.store(target.contributors, std::memory_order_relaxed);

				frozen.push_back(std::move(target));
			}
			return frozen;
		}

	}

	bool RegisterReplacement(ShaderReplacementRegistration a_registration)
	{
		auto& service = GetService();
		const bool installsPreDrawHook =
			(a_registration.stages & ShaderStageBit(ShaderStage::kPixel)) != 0;
		const auto admissible = [&service](
									const ShaderReplacementRegistration& a_candidate) {
			if (service.lifecycle != Lifecycle::kCollecting) {
				LogLateMutation("Replacement registration");
				return false;
			}
			if (a_candidate.tonemap && std::ranges::any_of(service.registrations, [&](const auto& route) { return route.tonemap && route.tonemap->mode == a_candidate.tonemap->mode; })) {
				L->error("Cinematic tonemap mode already registered. Cannot register '{}'.", a_candidate.contributor);
				return false;
			}
			if (!IsValidTarget(a_candidate.targetId)) {
				L->error("Replacement registration rejected: unknown target.");
				return false;
			}
			const auto& metadata = kTargets[ToIndex(a_candidate.targetId)];
			if (a_candidate.stages == 0 || (a_candidate.stages & ~kValidShaderStages) != 0) {
				L->error(
					"Replacement registration '{}' for '{}' rejected: invalid shader stage mask 0x{:X}.",
					a_candidate.contributor,
					metadata.name,
					a_candidate.stages);
				return false;
			}
			constexpr auto graphicsStages = ShaderStageBit(ShaderStage::kVertex) | ShaderStageBit(ShaderStage::kPixel);
			if (a_candidate.requiresGraphicsPair && a_candidate.stages != graphicsStages) {
				L->error("Replacement registration '{}' rejected: paired graphics stages require a vertex/pixel contribution.",
					a_candidate.contributor);
				return false;
			}
			return true;
		};

		{
			std::scoped_lock lock(service.mutex);
			if (!admissible(a_registration))
				return false;
		}

		// Active substrate uses b4-b7 and canonical scene depth at t17.
		render::EnsureSharedDataUpdateInstalled();
		// Consumer sampling and forced bindings share the engine draw anchor.
		if (installsPreDrawHook && !EnsureDeferredDrawAnchorInstalled()) {
			L->error(
				"Replacement registration '{}' for '{}' rejected: the deferred draw anchor is unavailable.",
				a_registration.contributor,
				kTargets[ToIndex(a_registration.targetId)].name);
			return false;
		}

		std::scoped_lock lock(service.mutex);
		if (!admissible(a_registration))
			return false;
		service.registrations.push_back(std::move(a_registration));
		return true;
	}

	bool RegisterShaderInjectionFinalizer(ShaderInjectionTarget a_target, ShaderInjectionBindCallback a_finalize)
	{
		auto& service = GetService();
		std::scoped_lock lock(service.mutex);
		if (service.lifecycle != Lifecycle::kCollecting) {
			LogLateMutation("Finalizer registration");
			return false;
		}
		if (!IsValidTarget(a_target) || !a_finalize)
			return false;
		service.finalizers[ToIndex(a_target)].push_back(std::move(a_finalize));
		return true;
	}

	bool ValidateShaderContributionName(std::string_view a_name, const ShaderDefineProvider& a_provider)
	{
		const auto* declaration = a_provider.GetShaderDefineDeclaration();
		if (!declaration) {
			L->error("Shader contribution '{}' has no declaration.", a_name);
			return false;
		}
		const auto& registry = GetShaderContributionRegistry();
		const auto found = std::ranges::find(registry, declaration, &ShaderContribution::provider);
		if (found == registry.end()) {
			L->error("Shader contribution '{}' is not registered in its ShaderDefines.h.", a_name);
			return false;
		}
		if (found->name != a_name) {
			L->error("Shader contribution '{}' is registered in ShaderDefines.h as '{}'.", a_name, found->name);
			return false;
		}
		return true;
	}

	namespace
	{
		bool SetBaselineShaderOwnership(
			ShaderInjectionTarget a_target,
			bool a_enabled)
		{
			if (!IsValidTarget(a_target)) {
				L->error(
					"Shader ownership rejected: unknown target.");
				return false;
			}

			auto& service = GetService();
			service.baselineOwnership[ToIndex(a_target)].store(a_enabled, std::memory_order_relaxed);
			return true;
		}

		bool SetShaderInjectionEnabled(bool a_enabled)
		{
			auto& service = GetService();
			service.enabled.store(a_enabled, std::memory_order_relaxed);
			return true;
		}
	}

	bool SetShaderInjectionRuntime(GameRuntime a_runtime)
	{
		auto& service = GetService();
		std::scoped_lock lock(service.mutex);
		if (service.lifecycle != Lifecycle::kCollecting) {
			LogLateMutation("Shader injection runtime");
			return false;
		}
		service.gameRuntime = a_runtime;
		return true;
	}

	void ApplyShaderOwnershipConfig(const feature_config::ShaderOwnershipConfig& a_config)
	{
		SetShaderInjectionEnabled(a_config.enableShaders);
		for (const auto& target : GetShaderInjectionTargets())
			SetBaselineShaderOwnership(target.id, a_config.targets[target.id]);
	}

	bool IsShaderInjectionEnabled() noexcept
	{
		return GetService().enabled.load(std::memory_order_relaxed);
	}

	feature_config::ShaderOwnershipConfig GetShaderOwnershipConfig() noexcept
	{
		auto& service = GetService();
		feature_config::ShaderOwnershipConfig config;
		config.enableShaders = service.enabled.load(std::memory_order_relaxed);
		for (const auto& target : GetShaderInjectionTargets())
			config.targets[target.id] = service.baselineOwnership[ToIndex(target.id)].load(std::memory_order_relaxed);
		return config;
	}

	std::vector<ShaderInjectionTarget> GetUnownedShaderTargets(std::string_view a_contributor)
	{
		auto& service = GetService();
		std::scoped_lock lock(service.mutex);
		std::vector<ShaderInjectionTarget> unowned;
		for (const auto& registration : service.registrations) {
			if (registration.contributor == a_contributor && !ShaderEnabled(registration.targetId) &&
				!std::ranges::contains(unowned, registration.targetId))
				unowned.push_back(registration.targetId);
		}
		return unowned;
	}

	bool ValidateShaderInjectionRoutes(
		std::string_view a_contributor,
		std::string& a_error)
	{
		auto& service = GetService();
		std::scoped_lock lock(service.mutex);
		if (service.lifecycle != Lifecycle::kPublished) {
			a_error = std::string(a_contributor) + " routes were validated before injection publication";
			return false;
		}
		const auto plan =
			service.published.load(std::memory_order_acquire);
		if (!plan || !plan->device) {
			a_error = std::string(a_contributor) + " routes were not published because the D3D11 device is unavailable";
			return false;
		}

		std::vector<const ShaderReplacementRegistration*> matched;
		bool foundRegistration = false;
		for (const auto& registration : service.registrations) {
			if (registration.contributor != a_contributor)
				continue;
			foundRegistration = true;

			const auto* metadata =
				GetShaderInjectionTarget(registration.targetId);
			if (!metadata) {
				a_error = "contributor '" + std::string(a_contributor) + "' registered an unknown shader-injection target";
				return false;
			}
			if ((registration.stages & metadata->supportedStages) == 0) {
				a_error = "'" + std::string(metadata->name) + "' has no supported shader stage for contributor '" + std::string(a_contributor) + "'";
				return false;
			}

			const auto& runtime =
				service.runtime[ToIndex(registration.targetId)];
			const auto* published =
				FindPublishedTarget(*plan, registration.targetId);
			if (!published) {
				a_error = "'" + std::string(metadata->name) + "' did not publish the registered route for contributor '" + std::string(a_contributor) + "'";
				if (!runtime.publicationError.empty()) {
					a_error += ": ";
					a_error += runtime.publicationError;
				}
				return false;
			}

			const auto contribution = std::ranges::find_if(
				published->contributions,
				[&](const ShaderReplacementRegistration& a_candidate) {
					return a_candidate.contributor == a_contributor && a_candidate.targetId == registration.targetId && a_candidate.stages == registration.stages && a_candidate.feature == registration.feature && !std::ranges::contains(matched, std::addressof(a_candidate));
				});
			if (contribution == published->contributions.end()) {
				a_error = "'" + std::string(metadata->name) + "' lost a registered route for contributor '" + std::string(a_contributor) + "'";
				return false;
			}
			matched.push_back(std::addressof(*contribution));
		}
		if (!foundRegistration) {
			a_error = "no shader routes were registered for contributor '" + std::string(a_contributor) + "'";
			return false;
		}

		a_error.clear();
		return true;
	}

	void FreezeAndCompileShaderInjections(ID3D11Device* a_device)
	{
		auto& service = GetService();
		std::vector<ShaderReplacementRegistration> registrations;
		GameRuntime gameRuntime = GameRuntime::kAE;

		{
			std::scoped_lock lock(service.mutex);
			if (service.lifecycle != Lifecycle::kCollecting)
				return;
			service.lifecycle = Lifecycle::kFrozen;
			gameRuntime = service.gameRuntime;
			registrations = service.registrations;
		}

		auto plan = std::make_shared<PublishedPlan>();
		plan->compilationCache =
			CreateCachingShaderVariantCompilationCache();
		plan->device.copy_from(a_device);
		plan->runtime = gameRuntime;
		std::size_t publishedTargets = 0;
		auto frozenTargets = FreezeTargets(registrations);

		if (!a_device) {
			L->error("Shader injection freeze failed: no D3D11 device.");
			for (const auto& frozenTarget : frozenTargets) {
				service.runtime[ToIndex(frozenTarget.metadata->id)]
					.publicationError = "no D3D11 device";
			}
		} else {
			plan->targets.reserve(frozenTargets.size());
			for (const auto& frozenTarget : frozenTargets) {
				const auto targetIndex =
					ToIndex(frozenTarget.metadata->id);
				auto& runtime = service.runtime[targetIndex];
				if (frozenTarget.metadata->id == ShaderInjectionTarget::kDfTiledLighting && !ComputeDispatchBridgeInstalled()) {
					runtime.publicationError =
						"RunComputeShader dispatch bridge is unavailable";
					L->error(
						"Shader injection target '{}' remains native: {}.",
						frozenTarget.metadata->name,
						runtime.publicationError);
					continue;
				}
				runtime.publicationError.clear();

				ShaderStageMask contributedStages = 0;
				for (const auto& contribution :
					frozenTarget.contributions) {
					contributedStages |= contribution.stages;
				}
				plan->targets.push_back(PublishedTarget{
					.id = frozenTarget.metadata->id,
					.contributedStages = contributedStages,
					.binds = frozenTarget.binds,
					.contributions = frozenTarget.contributions });
				++publishedTargets;
			}
		}
		service.published.store(plan, std::memory_order_release);
		service.bindingEpoch.fetch_add(1, std::memory_order_release);
		{
			std::scoped_lock lock(service.mutex);
			service.lifecycle = Lifecycle::kPublished;
		}
		if (publishedTargets == 0 && !registrations.empty()) {
			L->warn(
				"{} injection contributor(s) registered but no target was baked; all shaders remain stock.",
				registrations.size());
		}
		const auto summary = GetShaderInjectionSummary();
		L->info(
			"Shader injection freeze: targets published={}; native variants compile asynchronously from observed descriptors.",
			summary.published);
	}

	std::uint64_t GetShaderInjectionNativeDraws(ShaderInjectionTarget a_target) noexcept
	{
		return IsValidTarget(a_target) ? GetService().runtime[ToIndex(a_target)].frameNativeDraws.load(std::memory_order_relaxed) : 0;
	}

	ShaderInjectionTargetSnapshot GetShaderInjectionTargetSnapshot(
		ShaderInjectionTarget a_target)
	{
		ShaderInjectionTargetSnapshot snapshot;
		if (!IsValidTarget(a_target))
			return snapshot;

		auto& service = GetService();
		{
			std::scoped_lock lock(service.mutex);
			const auto& metadata = kTargets[ToIndex(a_target)];
			const auto& runtime = service.runtime[ToIndex(a_target)];
			const auto plan =
				service.published.load(std::memory_order_acquire);
			snapshot.id = a_target;
			snapshot.enabled = ShaderEnabled(a_target);
			snapshot.name = metadata.name;
			snapshot.published =
				plan && FindPublishedTarget(*plan, a_target);
			snapshot.contributors =
				runtime.contributors.load(std::memory_order_relaxed);
			snapshot.publicationError = runtime.publicationError;
			snapshot.matches = runtime.matches.load(std::memory_order_relaxed);
			snapshot.substitutions = runtime.substitutions.load(std::memory_order_relaxed);
			snapshot.passthroughCompileFail = runtime.passthroughCompileFail.load(std::memory_order_relaxed);
			snapshot.passthroughNotReady = runtime.passthroughNotReady.load(std::memory_order_relaxed);
			snapshot.dispatches =
				runtime.dispatches.load(std::memory_order_relaxed);
			snapshot.draws = runtime.draws.load(std::memory_order_relaxed);
			snapshot.computeBindCalls = runtime.computeBindCalls.load(std::memory_order_relaxed);
		}
		if ((SupportedStages(a_target) & ShaderStageBit(ShaderStage::kCompute)) != 0) {
			std::scoped_lock lock(service.nativeVariantMutex);
			snapshot.observedComputeShaders = static_cast<std::size_t>(std::ranges::count_if(
				service.nativeComputeOwners, [&](const auto& entry) { return entry.second.family.target == a_target; }));
		}
		return snapshot;
	}

	ShaderInjectionSummary GetShaderInjectionSummary() noexcept
	{
		ShaderInjectionSummary summary;
		auto& service = GetService();
		const auto plan =
			service.published.load(std::memory_order_acquire);
		summary.published = plan ? plan->targets.size() : 0;
		for (const auto& runtime : service.runtime) {
			summary.matches += runtime.matches.load(std::memory_order_relaxed);
			summary.substitutions += runtime.substitutions.load(std::memory_order_relaxed);
			summary.passthroughCompileFail += runtime.passthroughCompileFail.load(std::memory_order_relaxed);
			summary.passthroughNotReady += runtime.passthroughNotReady.load(std::memory_order_relaxed);
			summary.dispatches += runtime.dispatches.load(std::memory_order_relaxed);
		}
		summary.computeBridge = GetComputeDispatchBridgeStatus();
		summary.draw = CompletedDrawMetrics();
		return summary;
	}
}
