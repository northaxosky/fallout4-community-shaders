#include "RE/B/BSComputeShader.h"
#include "Render/ShaderInjection.h"

#include "Feature.h"
#include "Log.h"
#include "LogThrottle.h"
#include "Render/Engine.h"
#include "Render/FrameDispatcher.h"
#include "Render/NativeShaderFamily.h"
#include "Render/ShaderCompileGate.h"
#include "Render/ShaderFamilyDescriptor.h"
#include "Render/ShaderInjectionInternal.h"
#include "Render/ShaderVariantCompilation.h"
#include "Utils/ShaderCompile.h"
#include "Utils/ShaderInclude.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>

#include <REX/TScopeExit.h>

namespace cs::engine
{
	using namespace injection;

	namespace
	{
		auto* L = cs::log::Get("cs.render.shaderinjection");

		std::optional<ShaderInjectionTarget> ResolveNativeShaderTarget(
			const RE::BSShader& a_shader)
		{
			const auto* name = a_shader.GetFxpFilename();
			return ResolveGraphicsShaderTarget(
				static_cast<RE::BSShaderManager::ShaderEnum>(a_shader.shaderType),
				name ? name : "");
		}

		std::optional<NativeShaderFamilyContext>
		ResolveNativeShaderFamilyContext(RE::BSShader* a_shader)
		{
			if (!a_shader)
				return std::nullopt;
			const auto target = ResolveNativeShaderTarget(*a_shader);
			if (!target)
				return std::nullopt;
			const auto nativeName = a_shader->GetFxpFilename();

			NativeShaderFamilyContext result{
				.target = *target,
				.nativeName = nativeName ? nativeName : ""
			};
			if (*target != ShaderInjectionTarget::kImageSpace)
				return result;

			const auto* imagespace = static_cast<const RE::BSImagespaceShader*>(a_shader);
			const char* sourceGroup = imagespace->GetSourcePrefix();
			const char* className = imagespace->GetShaderClassName();
			const auto emitted = native::GetImageSpaceMacros(a_shader);
			if (!sourceGroup || !className || !emitted)
				return std::nullopt;
			result.nativeClassName = className;
			result.nativeSourceGroup = sourceGroup;
			for (std::size_t index = 0;
				index < emitted->count;
				++index) {
				result.nativeMacros.insert_or_assign(
					emitted->values[index].first,
					emitted->values[index].second);
			}
			return result;
		}

		// Rebuilds the shader's family; reload is the only event that changes it.
		std::shared_ptr<const NativeShaderFamilyContext> InternShaderFamily(RE::BSShader* a_shader)
		{
			std::shared_ptr<const NativeShaderFamilyContext> family;
			if (auto built = ResolveNativeShaderFamilyContext(a_shader))
				family = std::make_shared<const NativeShaderFamilyContext>(std::move(*built));
			auto& service = GetService();
			std::scoped_lock lock(service.nativeVariantMutex);
			service.shaderFamilies.insert_or_assign(a_shader, family);
			return family;
		}

	}

	std::shared_ptr<const NativeShaderFamilyContext> injection::FindShaderFamily(RE::BSShader* a_shader)
	{
		if (!a_shader)
			return nullptr;
		{
			auto& service = GetService();
			std::scoped_lock lock(service.nativeVariantMutex);
			if (const auto found = service.shaderFamilies.find(a_shader); found != service.shaderFamilies.end())
				return found->second;
		}
		return InternShaderFamily(a_shader);
	}

	namespace
	{
		std::shared_ptr<NativeVariant> MakeNativeVariant(const NativeVariantKey& a_key)
		{
			auto variant = std::make_shared<NativeVariant>();
			variant->target = a_key.family.target;
			variant->stage = a_key.stage;
			return variant;
		}

		// Requests the compile; candidate stays without one when none is possible.
		void PrepareNativeVariant(
			const PublishedPlan& a_plan,
			const PublishedTarget& a_target,
			const NativeVariantKey& a_key,
			const std::shared_ptr<NativeVariant>& candidate)
		{
			auto& service = GetService();
			const auto descriptor = a_key.View();
			const REX::TScopeExit settle{ [variant = candidate.get()]() noexcept {
				variant->settled.store(true, std::memory_order_release);
			} };

			auto family = BuildShaderFamilyCompilationDescriptor(descriptor);
			if (!family) {
				bool reportUnsupported = false;
				if (IsValidTarget(descriptor.target)) {
					std::scoped_lock lock(service.nativeVariantMutex);
					const auto entry = service.nativeVariants.find(a_key);
					// An invalidated candidate must not consume the new generation's notice.
					if (entry != service.nativeVariants.end() && entry->second == candidate) {
						reportUnsupported = !std::exchange(
							service.unsupportedNativeVariantReported[ToIndex(descriptor.target)],
							true);
					}
				}
				if (reportUnsupported) {
					L->info(
						"{}: native variants without a reconstruction stay stock (first: {}, stage {}, descriptor {:#010x})",
						kTargets[ToIndex(descriptor.target)].name,
						descriptor.nativeName,
						static_cast<unsigned>(descriptor.stage),
						descriptor.descriptor);
				}
				return;
			}

			std::string error;
			const auto* metadata =
				GetShaderInjectionTarget(descriptor.target);
			if (!metadata) {
				return;
			}
			auto effective = BuildEffectiveShaderCompileRequest(
				*metadata,
				descriptor.stage,
				*family,
				a_target.contributions,
				a_plan.runtime,
				&error);
			if (!effective) {
				L->error(
					"Native descriptor compile request rejected for '{}/{}/{:#010x}': {}",
					metadata->name,
					ShaderStageName(descriptor.stage),
					descriptor.descriptor,
					error);
				return;
			}
			if (a_key.scoped)
				effective->defines.insert_or_assign(std::string(a_key.scoped->name), "1");

			ShaderVariantCompilationRequest request;
			request.device = a_plan.device;
			request.sourcePath = std::filesystem::path(util::kDefaultShaderRoot) / effective->sourcePath;
			request.entryPoint = effective->entryPoint;
			request.profile = effective->profile;
			request.stage = descriptor.stage;
			request.familyId =
				static_cast<std::uint32_t>(descriptor.target);
			request.descriptor = descriptor.descriptor;
			request.owner =
				!descriptor.nativeClassName.empty() ?
					std::string(descriptor.nativeClassName) :
					std::string(descriptor.nativeName);
			if (!descriptor.nativeSourceGroup.empty()) {
				request.owner += "|";
				request.owner += descriptor.nativeSourceGroup;
			}
			request.defines.reserve(effective->defines.size());
			for (const auto& define : effective->defines)
				request.defines.push_back(define);

			auto compilation =
				a_plan.compilationCache->Request(std::move(request));
			if (!compilation) {
				L->error(
					"Native descriptor compile failed for '{}/{}/{:#010x}': {}",
					metadata->name,
					ShaderStageName(descriptor.stage),
					descriptor.descriptor,
					"compilation cache rejected request");
				service.runtime[ToIndex(descriptor.target)]
					.passthroughCompileFail.fetch_add(
						1, std::memory_order_relaxed);
				return;
			}

			{
				std::scoped_lock lock(candidate->mutex);
				candidate->compilation = std::move(compilation);
				candidate->effectiveDefines =
					std::move(effective->defines);
			}
		}

		std::shared_ptr<NativeVariant> FindOrPrepareNativeVariant(
			const PublishedPlan& a_plan,
			const PublishedTarget& a_target,
			const NativeVariantKey& a_key)
		{
			auto& service = GetService();
			std::shared_ptr<NativeVariant> candidate;
			{
				std::scoped_lock lock(service.nativeVariantMutex);
				if (service.blockedVariant == a_key)
					return nullptr;
				const auto entry = service.nativeVariants.find(a_key);
				if (entry != service.nativeVariants.end())
					return entry->second;
				const std::string sourceName(ResolveShaderSourceName(a_key.View()));
				const auto [source, inserted] = service.shaderSourceAvailability.try_emplace(
					sourceName, false);
				if (inserted)
					source->second = IsShaderSourceAvailable(util::kDefaultShaderRoot, sourceName);
				if (!source->second)
					return nullptr;
				candidate = MakeNativeVariant(a_key);
				service.nativeVariants.emplace(a_key, candidate);
			}
			PrepareNativeVariant(a_plan, a_target, a_key, candidate);
			return candidate;
		}

		bool QueueNativeVariant(const NativeVariantKey& a_key)
		{
			// Background mode compiles on first draw, not at shader load.
			if (!ShaderCompileBlocksPlay())
				return false;
			if (!IsValidTarget(a_key.family.target))
				return false;
			const auto plan =
				GetService().published.load(std::memory_order_acquire);
			if (!plan)
				return false;
			const auto* target =
				FindPublishedTarget(*plan, a_key.family.target);
			if (!target || !ScopedDefinePublished(*target, a_key))
				return false;
			return static_cast<bool>(
				FindOrPrepareNativeVariant(*plan, *target, a_key));
		}

		template <class TShader>
		TShader* AcquireNativeReplacement(
			const PublishedPlan& a_plan,
			const PublishedTarget& a_target,
			const NativeVariantKey& a_key,
			AcquireOutcome& a_outcome)
		{
			a_outcome = {};
			a_outcome.variant = FindOrPrepareNativeVariant(
				a_plan, a_target, a_key);
			const auto& variant = a_outcome.variant;
			if (!variant)
				return nullptr;
			// Read before the compilation so a concurrently prepared one is visible.
			const bool settled = variant->settled.load(std::memory_order_acquire);
			std::shared_ptr<ShaderVariantCompilationHandle> compilation;
			{
				std::scoped_lock lock(variant->mutex);
				compilation = variant->compilation;
			}
			if (!settled)
				a_outcome.pending = { variant, compilation };
			if (!compilation)
				return nullptr;
			auto shader = compilation->Acquire();
			if (!shader) {
				auto& runtime =
					GetService().runtime[ToIndex(a_key.family.target)];
				if (compilation->GetState() == ShaderVariantCompilationState::kFailed) {
					if (!variant->failureObserved.exchange(
							true, std::memory_order_relaxed)) {
						runtime.passthroughCompileFail.fetch_add(
							1, std::memory_order_relaxed);
					}
				} else {
					a_outcome.pending = { variant, compilation };
					if (!variant->pendingObserved.exchange(
							true, std::memory_order_relaxed)) {
						a_plan.compilationCache->Demand(compilation);
						runtime.passthroughNotReady.fetch_add(
							1, std::memory_order_relaxed);
					}
				}
				return nullptr;
			}
			a_outcome.pending = {};

			variant->samplers.store(compilation->GetSamplerUse());
			return static_cast<TShader*>(shader.detach());
		}

		template <class TWrapper, class TD3DShader>
		TWrapper* CacheNativeReplacementWrapper(
			NativeVariant& a_variant,
			TWrapper* a_nativeWrapper,
			TD3DShader* a_replacement)
		{
			if (!a_nativeWrapper || !a_replacement)
				return nullptr;

			std::scoped_lock lock(a_variant.mutex);
			if (const auto existing = a_variant.wrappers.find(a_nativeWrapper);
				existing != a_variant.wrappers.end()) {
				return reinterpret_cast<TWrapper*>(
					existing->second.storage.get());
			}

			std::size_t trailingBytecodeSize = 0;
			if constexpr (
				std::is_same_v<TWrapper, RE::BSGraphics::VertexShader> || std::is_same_v<
																			  TWrapper,
																			  RE::BSGraphics::ComputeShader>) {
				trailingBytecodeSize = a_nativeWrapper->byteCodeSize;
			}
			if (trailingBytecodeSize > std::numeric_limits<std::size_t>::max() - sizeof(TWrapper)) {
				return nullptr;
			}
			auto storage = std::make_unique<std::byte[]>(
				sizeof(TWrapper) + trailingBytecodeSize);
			std::memcpy(
				storage.get(),
				a_nativeWrapper,
				sizeof(TWrapper) + trailingBytecodeSize);
			auto* wrapper =
				reinterpret_cast<TWrapper*>(storage.get());
			wrapper->shader =
				reinterpret_cast<decltype(wrapper->shader)>(
					a_replacement);
			winrt::com_ptr<ID3D11DeviceChild> shaderLifetime;
			if (FAILED(a_replacement->QueryInterface(
					IID_PPV_ARGS(shaderLifetime.put())))) {
				return nullptr;
			}
			const auto [inserted, unused] =
				a_variant.wrappers.emplace(
					a_nativeWrapper,
					NativeReplacementWrapper{
						.storage = std::move(storage),
						.shader = std::move(shaderLifetime) });
			return reinterpret_cast<TWrapper*>(
				inserted->second.storage.get());
		}

	}

	bool RegisterCinematicTonemap(ShaderInjectionFeature& a_owner, TonemapMode a_mode,
		ID3D11PixelShader* a_normal, ID3D11PixelShader* a_fade, TonemapBind a_bind, TonemapReady a_ready,
		CinematicOverrides a_overrides)
	{
		if (!a_normal || !a_fade || a_mode >= TonemapMode::kCount || !a_bind || (a_overrides.gamma == nullptr) != (a_overrides.skipLut == nullptr))
			return false;
		auto shaders = std::make_shared<CinematicTonemap>();
		shaders->owner = &a_owner;
		shaders->mode = a_mode;
		const auto set = [&](CinematicPass pass, ID3D11PixelShader* shader, TonemapBind bind, TonemapReady ready) {
			auto& program = shaders->Get(pass);
			program.shader.copy_from(shader);
			program.bind = bind;
			program.ready = ready;
		};
		using enum CinematicPass;
		set(kNormal, a_normal, a_bind, a_ready);
		set(kFade, a_fade, a_bind, a_ready);
		set(kGamma, a_overrides.gamma, a_overrides.bindGamma, a_overrides.skipLut);
		if (a_overrides.skipDof) {
			winrt::com_ptr<ID3D11Device> device;
			a_normal->GetDevice(device.put());
			for (auto pass : { kDepth, kDepthFog, kBokeh, kBokehFog }) {
				const bool bokeh = pass == kBokeh || pass == kBokehFog;
				const wchar_t* path = bokeh ? L"Data\\Shaders\\ISBokehBlur.hlsl" : L"Data\\Shaders\\ISDepthOfField.hlsl";
				std::vector<std::pair<const char*, const char*>> defines{ { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" }, { "FO4_SKIP_DOF", "1" } };
				if (bokeh)
					defines.emplace_back("COMPOSITE", "1");
				if (pass == kDepthFog || pass == kBokehFog)
					defines.emplace_back("FOGGED", "1");
				std::string error;
				const auto blob = util::CompileShaderToBlob(path, defines, "ps_5_0", "main", &error);
				winrt::com_ptr<ID3D11PixelShader> shader;
				if (!blob || FAILED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put()))) {
					L->warn("Keeping native depth of field for {}. {}", a_owner.GetName(), error);
					for (auto p : { kDepth, kDepthFog, kBokeh, kBokehFog })
						shaders->Get(p) = {};
					break;
				}
				const auto bind = pass == kDepthFog ? a_overrides.bindDofFog :
				                  pass == kBokeh    ? a_overrides.bindBokeh :
				                  pass == kBokehFog ? a_overrides.bindBokehFog :
				                                      nullptr;
				set(pass, shader.get(), bind ? bind : a_overrides.bindDof, a_overrides.skipDof);
			}
		}
		return RegisterReplacement({ .targetId = ShaderInjectionTarget::kImageSpace,
			.contributor = std::string(a_owner.GetName()),
			.feature = &a_owner,
			.tonemap = std::move(shaders) });
	}

	bool IsCinematicTonemapEnabled(TonemapMode a_mode) noexcept
	{
		const auto plan = GetService().published.load(std::memory_order_acquire);
		const auto* target = plan ? FindPublishedTarget(*plan, ShaderInjectionTarget::kImageSpace) : nullptr;
		if (!target)
			return false;
		// Match the priority used by the draw bindings even if registration order differs.
		bool enabled = false;
		for (const auto& entry : target->contributions) {
			const auto& route = entry.tonemap;
			if (!route || route->mode > a_mode)
				continue;
			const auto ready = route->Get(CinematicPass::kNormal).ready;
			if (!route->owner->IsInjectionOperational() || !route->owner->IsHealthy() || !route->owner->IsEnabled() ||
				(ready && !ready()))
				continue;
			if (route->mode < a_mode)
				return false;
			enabled = true;
		}
		return enabled;
	}

	std::unique_ptr<TonemapBindings> injection::ResolveCinematicTonemap(const PublishedTarget& a_target, const NativeVariantKey& a_key,
		RE::BSGraphics::PixelShader* a_native)
	{
		const auto& family = a_key.family;
		const auto pass = GetCinematicPass(family.nativeSourceGroup, family.nativeClassName,
			family.nativeMacros.contains("COMPOSITE"), family.nativeMacros.contains("FOGGED"));
		if (pass == CinematicPass::kCount)
			return {};

		std::unique_ptr<TonemapBindings> bindings;
		for (const auto& route : a_target.contributions) {
			if (!route.tonemap)
				continue;
			auto& program = route.tonemap->Get(pass);
			if (!program.shader)
				continue;
			auto& service = GetService();
			std::scoped_lock lock(service.nativeVariantMutex);
			if (service.blockedVariant == a_key)
				return {};
			if (!program.variant)
				program.variant = std::make_shared<NativeVariant>();
			if (!bindings)
				bindings = std::make_unique<TonemapBindings>();
			(*bindings)[std::to_underlying(route.tonemap->mode)] = {
				.owner = route.tonemap->owner,
				.pixel = CacheNativeReplacementWrapper(*program.variant, a_native, program.shader.get()),
				.bind = program.bind,
				.ready = program.ready
			};
		}
		return bindings;
	}

	void injection::RecordNativeComputeShader(
		NativeVariantKey a_key,
		ID3D11ComputeShader* a_shader,
		bool a_prequeue)
	{
		if (!IsValidTarget(a_key.family.target) || !a_shader)
			return;
		{
			auto& service = GetService();
			std::scoped_lock lock(service.nativeVariantMutex);
			service.nativeComputeOwners.insert_or_assign(
				a_shader, a_key);
		}
		if (a_prequeue)
			std::ignore = QueueNativeVariant(a_key);
	}

	template <class TWrapper, class TD3DShader>
	TWrapper* injection::AcquireNativeReplacementWrapper(
		const PublishedPlan& a_plan,
		const PublishedTarget& a_target,
		const NativeVariantKey& a_key,
		TWrapper* a_nativeWrapper,
		AcquireOutcome* a_outcome)
	{
		if (!a_nativeWrapper)
			return nullptr;
		AcquireOutcome local;
		auto& outcome = a_outcome ? *a_outcome : local;
		auto* replacement = AcquireNativeReplacement<TD3DShader>(
			a_plan, a_target, a_key, outcome);
		if (!replacement)
			return nullptr;
		winrt::com_ptr<TD3DShader> replacementReference;
		replacementReference.attach(replacement);
		return CacheNativeReplacementWrapper(
			*outcome.variant, a_nativeWrapper, replacementReference.get());
	}

	template RE::BSGraphics::VertexShader* injection::AcquireNativeReplacementWrapper<RE::BSGraphics::VertexShader, ID3D11VertexShader>(
		const PublishedPlan&, const PublishedTarget&, const NativeVariantKey&, RE::BSGraphics::VertexShader*, AcquireOutcome*);
	template RE::BSGraphics::PixelShader* injection::AcquireNativeReplacementWrapper<RE::BSGraphics::PixelShader, ID3D11PixelShader>(
		const PublishedPlan&, const PublishedTarget&, const NativeVariantKey&, RE::BSGraphics::PixelShader*, AcquireOutcome*);
	template RE::BSGraphics::ComputeShader* injection::AcquireNativeReplacementWrapper<RE::BSGraphics::ComputeShader, ID3D11ComputeShader>(
		const PublishedPlan&, const PublishedTarget&, const NativeVariantKey&, RE::BSGraphics::ComputeShader*, AcquireOutcome*);

	bool PrepareShaderInjectionVariants(std::span<const ShaderFamilyDescriptor> a_variants,
		std::string& a_error)
	{
		const auto plan = GetService().published.load(std::memory_order_acquire);
		if (!plan) {
			a_error = "Shader variants requested before injection publication";
			return false;
		}
		std::vector<std::shared_ptr<ShaderVariantCompilationHandle>> handles;
		for (const auto& descriptor : a_variants) {
			const auto* target = FindPublishedTarget(*plan, descriptor.target);
			const auto variant = target ?
			                         FindOrPrepareNativeVariant(*plan, *target, NativeVariantKey::From(descriptor)) :
			                         nullptr;
			if (!variant) {
				a_error = "Required shader variant has no published route";
				return false;
			}
			std::scoped_lock lock(variant->mutex);
			if (!variant->compilation) {
				a_error = "Required shader variant has no compilation";
				return false;
			}
			handles.push_back(variant->compilation);
		}
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
		for (const auto& handle : handles) {
			while (handle->GetState() == ShaderVariantCompilationState::kPending &&
				   std::chrono::steady_clock::now() < deadline)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			if (handle->GetState() != ShaderVariantCompilationState::kReady) {
				a_error = handle->GetState() == ShaderVariantCompilationState::kFailed ?
				              handle->GetError() :
				              "Required shader compilation timed out";
				return false;
			}
		}
		a_error.clear();
		return true;
	}

	bool injection::NativePixelForcesEarlyDepthStencil(
		const RE::BSGraphics::PixelShader* a_nativePixel) noexcept
	{
		if (!a_nativePixel || !a_nativePixel->shader)
			return false;
		auto& service = GetService();
		std::scoped_lock lock(service.nativeVariantMutex);
		const auto metadata = service.nativeShaderMetadata.find(
			reinterpret_cast<ID3D11DeviceChild*>(
				a_nativePixel->shader));
		return metadata != service.nativeShaderMetadata.end() && metadata->second.forceEarlyDepthStencil;
	}

	namespace
	{
		// a_key, then each scoped define that reaches it.
		template <class TVisit>
		void VisitGraphicsVariants(NativeVariantKey a_key, TVisit& a_visit)
		{
			a_visit(a_key, nullptr);
			for (const auto* scoped : GetScopedShaderDefineRegistry()) {
				if (!ScopedDefineReaches(*scoped, a_key))
					continue;
				a_key.scoped = scoped;
				a_visit(a_key, nullptr);
			}
		}

		// Each loaded technique of a shader; compute entries carry their object.
		template <class TVisit>
		void ForEachNativeTechnique(
			const RE::BSShader& a_shader,
			const NativeShaderFamilyContext& a_family,
			TVisit&& a_visit)
		{
			const auto supportedStages = SupportedStages(a_family.target);
			if ((supportedStages & ShaderStageBit(ShaderStage::kVertex)) != 0) {
				for (auto* entry : a_shader.GetVertexShaders()) {
					if (entry && entry->shader)
						VisitGraphicsVariants(NativeVariantKey{ a_family, ShaderStage::kVertex, entry->id }, a_visit);
				}
			}
			if ((supportedStages & ShaderStageBit(ShaderStage::kPixel)) != 0) {
				for (auto* entry : a_shader.GetPixelShaders()) {
					if (entry && entry->shader) {
						VisitGraphicsVariants(
							NativeVariantKey{ a_family, ShaderStage::kPixel, entry->id, NativePixelForcesEarlyDepthStencil(entry) },
							a_visit);
					}
				}
			}
			if ((supportedStages & ShaderStageBit(ShaderStage::kCompute)) != 0) {
				for (auto* entry : a_shader.GetComputeShaders()) {
					if (entry && entry->shader) {
						a_visit(
							NativeVariantKey{ a_family, ShaderStage::kCompute, entry->id },
							reinterpret_cast<ID3D11ComputeShader*>(entry->shader));
					}
				}
			}
		}

		void PrewarmVariants(std::span<const ShaderInjectionTarget> a_targets, bool a_all)
		{
			auto& service = GetService();
			const auto plan = service.published.load(std::memory_order_acquire);
			if (!plan)
				return;
			std::array<std::size_t, static_cast<std::size_t>(ShaderInjectionTarget::kCount)> perTarget{};
			std::size_t total = 0;
			const auto prewarm = [&](const NativeVariantKey& a_key) {
				const auto targetId = a_key.family.target;
				if ((!a_all && std::ranges::find(a_targets, targetId) == a_targets.end()) ||
					(SupportedStages(targetId) & ShaderStageBit(a_key.stage)) == 0)
					return;
				const auto* target = FindPublishedTarget(*plan, targetId);
				if (!target || target->contributions.empty() || !ScopedDefinePublished(*target, a_key))
					return;
				const auto variant = FindOrPrepareNativeVariant(*plan, *target, a_key);
				if (!variant)
					return;
				std::scoped_lock lock(variant->mutex);
				if (variant->compilation) {
					++perTarget[ToIndex(targetId)];
					++total;
				}
			};
			std::vector<std::pair<const RE::BSShader*, std::shared_ptr<const NativeShaderFamilyContext>>> families;
			std::vector<NativeVariantKey> computeKeys;
			{
				std::scoped_lock lock(service.nativeVariantMutex);
				for (const auto& [shader, family] : service.shaderFamilies) {
					if (family)
						families.emplace_back(shader, family);
				}
				for (const auto& owner : service.nativeComputeOwners)
					computeKeys.push_back(owner.second);
			}
			for (const auto& [shader, family] : families) {
				// Compute entries are covered by their recorded owners below.
				ForEachNativeTechnique(*shader, *family, [&](const NativeVariantKey& a_key, ID3D11ComputeShader* a_compute) {
					if (!a_compute)
						prewarm(a_key);
				});
			}
			for (const auto& key : computeKeys)
				prewarm(key);
			std::string breakdown;
			for (const auto& metadata : kTargets) {
				if (const auto count = perTarget[ToIndex(metadata.id)]) {
					breakdown += std::format("{}{}={}", breakdown.empty() ? "" : ", ", metadata.name, count);
				}
			}
			L->info("Shader prewarm: {} variants queued ({})", total, breakdown.empty() ? "none" : breakdown);
		}

		// Runs one boundary after retirement; the batch frees when the task does.
		void ForgetRetiredWrappers(std::span<const std::shared_ptr<NativeVariant>> a_retired) noexcept
		{
			auto* context = GetActiveContext();
			if (!context)
				return;
			auto& state = context->shadowState;
			for (const auto& variant : a_retired) {
				std::scoped_lock lock(variant->mutex);
				for (const auto& wrapper : variant->wrappers | std::views::values) {
					// A reused address would make the engine skip its next rebind.
					const void* storage = wrapper.storage.get();
					if (state.currentVertexShader == storage)
						state.currentVertexShader = nullptr;
					if (state.currentPixelShader == storage)
						state.currentPixelShader = nullptr;
				}
			}
		}

		// Caller holds nativeVariantMutex; wrappers outlive the current frame.
		template <class TPredicate>
		void RetireNativeVariants(Service& a_service, TPredicate a_dropped)
		{
			auto& retired = a_service.retiredVariants;
			// The effect stays compiled, but the copied native constant tables belong to this generation.
			if (a_dropped(NativeVariantKey{ .family = { .target = ShaderInjectionTarget::kImageSpace } })) {
				for (const auto& route : a_service.registrations) {
					if (!route.tonemap)
						continue;
					for (auto& program : route.tonemap->programs) {
						if (program.variant)
							retired.push_back(std::move(program.variant));
					}
				}
			}
			std::erase_if(a_service.nativeVariants, [&](auto& a_entry) {
				if (!a_dropped(a_entry.first))
					return false;
				retired.push_back(std::move(a_entry.second));
				return true;
			});
			a_service.bindingEpoch.fetch_add(1, std::memory_order_release);
			if (retired.empty())
				return;
			if (render::GetFrameDispatcher().Post([batch = retired] { ForgetRetiredWrappers(batch); }))
				retired.clear();
			else
				L->warn("Frame queue is full; {} retired shader variants wait for the next rebuild", retired.size());
		}
	}

	void RebuildShaderInjectionVariants(std::span<const ShaderInjectionTarget> a_targets)
	{
		if (a_targets.empty())
			return;
		auto& service = GetService();
		{
			std::scoped_lock lock(service.nativeVariantMutex);
			RetireNativeVariants(service, [a_targets](const NativeVariantKey& a_key) {
				return std::ranges::find(a_targets, a_key.family.target) != a_targets.end();
			});
		}
		PrewarmVariants(a_targets, false);
	}

	std::shared_ptr<ShaderVariantCompilationCache> GetShaderVariantCompilationCache(ID3D11Device* a_device) noexcept
	{
		const auto plan = GetService().published.load(std::memory_order_acquire);
		return plan && a_device && plan->device.get() == a_device ? plan->compilationCache : nullptr;
	}

	void ResetShaderInjectionVariants()
	{
		auto& service = GetService();
		const auto plan =
			service.published.load(std::memory_order_acquire);
		if (!plan || !plan->compilationCache)
			return;

		plan->compilationCache->Invalidate();
		{
			std::scoped_lock lock(service.nativeVariantMutex);
			RetireNativeVariants(service, [](const NativeVariantKey&) { return true; });
			service.shaderSourceAvailability.clear();
			service.unsupportedNativeVariantReported.fill(false);
		}
		PrewarmVariants({}, true);
	}

	namespace
	{
		struct ReloadedVariant
		{
			NativeVariantKey key;
			std::shared_ptr<NativeVariant> live;
			// Unlocked reads: only the frame thread sees it until it goes live.
			std::shared_ptr<NativeVariant> fresh;
		};

		// Frame thread only.
		std::vector<ReloadedVariant> g_reloading;
	}

	void BeginShaderVariantReload(const std::function<bool(const std::filesystem::path&)>& a_edited)
	{
		auto& service = GetService();
		const auto plan = service.published.load(std::memory_order_acquire);
		if (!plan || !plan->compilationCache)
			return;
		g_reloading.clear();
		// A new generation makes the compiler read the sources again.
		plan->compilationCache->Invalidate();
		{
			std::scoped_lock lock(service.nativeVariantMutex);
			service.shaderSourceAvailability.clear();
			for (const auto& [key, live] : service.nativeVariants) {
				std::scoped_lock variantLock(live->mutex);
				// The new generation also cancelled every compile still queued.
				if (live->compilation && (live->compilation->GetState() != ShaderVariantCompilationState::kReady || a_edited(GetShaderPath(ResolveShaderSourceName(key.View())))))
					g_reloading.emplace_back(key, live, MakeNativeVariant(key));
			}
		}
		for (const auto& entry : g_reloading) {
			if (const auto* target = FindPublishedTarget(*plan, entry.key.family.target))
				PrepareNativeVariant(*plan, *target, entry.key, entry.fresh);
		}
	}

	std::optional<ShaderVariantReload> FinishShaderVariantReload()
	{
		if (std::ranges::any_of(g_reloading, [](const auto& a_entry) {
				return a_entry.fresh->compilation && a_entry.fresh->compilation->GetState() == ShaderVariantCompilationState::kPending;
			}))
			return std::nullopt;
		ShaderVariantReload result;
		auto& service = GetService();
		decltype(service.nativeVariants) ready;
		std::scoped_lock lock(service.nativeVariantMutex);
		for (auto& [key, live, fresh] : std::exchange(g_reloading, {})) {
			// A cache clear or define change already replaced this one.
			const auto current = service.nativeVariants.find(key);
			if (current == service.nativeVariants.end() || current->second != live)
				continue;
			const auto compilation = fresh->compilation;
			if (compilation && compilation->GetState() == ShaderVariantCompilationState::kReady) {
				ready.emplace(key, std::move(fresh));
				continue;
			}
			++result.failed;
			if (result.error.empty() && compilation)
				result.error = compilation->GetError();
		}
		result.replaced = ready.size();
		if (!ready.empty()) {
			RetireNativeVariants(service, [&](const NativeVariantKey& a_key) { return ready.contains(a_key); });
			service.nativeVariants.merge(ready);
		}
		return result;
	}

	void StopNativeShaderVariantCompilations() noexcept
	{
		const auto plan =
			GetService().published.load(std::memory_order_acquire);
		if (plan && plan->compilationCache)
			plan->compilationCache->Stop();
	}

	void SetNativeShaderCompileConcurrency(std::size_t a_limit)
	{
		const auto plan =
			GetService().published.load(std::memory_order_acquire);
		if (plan && plan->compilationCache)
			plan->compilationCache->SetConcurrency(a_limit);
	}

	void ObserveNativeShader(
		RE::BSShader* a_shader,
		bool a_streamIsGood) noexcept
	{
		if (!a_shader || !a_streamIsGood)
			return;
		try {
			const auto family = InternShaderFamily(a_shader);
			GetService().bindingEpoch.fetch_add(1, std::memory_order_release);
			if (!family)
				return;
			ForEachNativeTechnique(
				*a_shader,
				*family,
				[](const NativeVariantKey& a_key, ID3D11ComputeShader* a_compute) {
					if (a_compute)
						RecordNativeComputeShader(a_key, a_compute, true);
					else
						std::ignore = QueueNativeVariant(a_key);
				});
		} catch (const std::exception& e) {
			CS_LOG_EVERY_MS(
				L,
				2000,
				spdlog::level::warn,
				"Native shader load prequeue failed: {}.",
				e.what());
		} catch (...) {
			CS_LOG_EVERY_MS(
				L,
				2000,
				spdlog::level::warn,
				"Native shader load prequeue failed.");
		}
	}

	namespace
	{
		thread_local unsigned g_observationBypassDepth = 0;
		std::mutex g_creationHookMutex;

		void ObserveNativePixelShaderBytecode(
			const void* a_bytecode,
			std::size_t a_bytecodeLength,
			ID3D11DeviceChild* a_shader) noexcept
		{
			if (!a_bytecode || a_bytecodeLength == 0 || !a_shader) {
				return;
			}
			winrt::com_ptr<ID3D11ShaderReflection> reflection;
			if (FAILED(D3DReflect(
					a_bytecode,
					a_bytecodeLength,
					IID_PPV_ARGS(reflection.put())))) {
				return;
			}
			Service::NativeShaderMetadata metadata;
			metadata.forceEarlyDepthStencil =
				(reflection->GetRequiresFlags() & D3D_SHADER_REQUIRES_EARLY_DEPTH_STENCIL) != 0;
			auto& service = GetService();
			std::scoped_lock lock(service.nativeVariantMutex);
			service.nativeShaderMetadata.insert_or_assign(a_shader, metadata);
		}

		struct CreatePixelShaderHook
		{
			static HRESULT STDMETHODCALLTYPE thunk(
				ID3D11Device* a_this,
				const void* a_bytecode,
				SIZE_T a_bytecodeLength,
				ID3D11ClassLinkage* a_linkage,
				ID3D11PixelShader** a_out)
			{
				const auto result = func(
					a_this, a_bytecode, a_bytecodeLength, a_linkage, a_out);
				if (SUCCEEDED(result) && a_out && *a_out && g_observationBypassDepth == 0)
					ObserveNativePixelShaderBytecode(a_bytecode, a_bytecodeLength, *a_out);
				return result;
			}

			static inline decltype(&thunk) func = nullptr;
		};
	}

	void InstallNativeShaderCreationHooks(ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		std::scoped_lock lock(g_creationHookMutex);
		if (!CreatePixelShaderHook::func)
			stl::detour_vfunc<15, CreatePixelShaderHook>(a_device);
	}

	ScopedNativeShaderObservationBypass::ScopedNativeShaderObservationBypass() noexcept
	{
		++g_observationBypassDepth;
	}

	ScopedNativeShaderObservationBypass::~ScopedNativeShaderObservationBypass() noexcept
	{
		--g_observationBypassDepth;
	}
}
