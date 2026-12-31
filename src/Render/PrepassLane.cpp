#include "Render/PrepassLane.h"

#include "Feature.h"
#include "Log.h"
#include "PCH.h"
#include "Render/Engine.h"
#include "Render/FrameBindings.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/PrepassTechnique.h"
#include "Render/ShaderHookSupport.h"
#include "Render/ShaderObservers.h"
#include "Render/ShaderSubclassHooks.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <format>
#include <span>
#include <vector>

#include "RE/A/Actor.h"
#include "RE/B/BSDFPrePassShader.h"
#include "RE/B/BSGeometry.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSShaderProperty.h"
#include "RE/N/NiRTTI.h"
#include "RE/N/NiTexture.h"
#include "RE/T/TESObjectREFR.h"

namespace cs::engine
{
	RE::BSLightingShaderProperty* PrepassDrawContext::LightingProperty() noexcept
	{
		if (!_lightingProperty) {
			auto* property = pass->GetShaderProperty();
			// Grass derives from the lighting property, but its RTTI skips it.
			static const REL::Relocation<const RE::NiRTTI*> grass{ RE::Ni_RTTI::BSGrassShaderProperty };
			_lightingProperty = property && property->GetRTTI() == grass.get() ? static_cast<RE::BSLightingShaderProperty*>(property) :
			                                                                     netimmerse_cast<RE::BSLightingShaderProperty*>(property);
		}
		return *_lightingProperty;
	}

	RE::TESObjectREFR* PrepassDrawContext::Reference() noexcept
	{
		// FO4: the owner comes from the scene graph; there is no user data.
		if (!_reference)
			_reference = RE::TESObjectREFR::FindReferenceFor3D(pass->geometry);
		return *_reference;
	}

	const RE::Actor* PrepassDrawContext::Actor() noexcept
	{
		const auto* reference = Reference();
		return reference ? reference->As<RE::Actor>() : nullptr;
	}

	const RE::TESRace* PrepassDrawContext::Race() noexcept
	{
		const auto* actor = Actor();
		return actor ? actor->race : nullptr;
	}

	namespace
	{
		auto* L = cs::log::Get("cs.render.prepasslane");

		constexpr std::size_t kPrepassFlagSlots = 32;
		constexpr std::size_t kPrepassBakePaths = 2;

		struct ClassifierCounts
		{
			std::atomic<std::uint64_t> classified{ 0 };
			std::atomic<std::uint64_t> flagged{ 0 };
		};

		template <class Classifier>
		struct Registered
		{
			Classifier classify = nullptr;
			Feature* owner = nullptr;
		};

		// Written only during Load, before rendering, so reads need no lock.
		std::array<Registered<PrepassDrawClassifier>, kPrepassFlagSlots> g_flagClassifiers{};
		struct RecordOwner
		{
			PrepassRecordOwner records;
			Feature* owner = nullptr;
		};

		std::vector<RecordOwner> g_recordOwners;
		bool g_landRecords = false;
		Registered<PrepassGrassClassifier> g_grassClassifier;
		Registered<PrepassActorClassifier> g_actorClassifier;
		std::uint32_t g_activeFlags = 0;
		bool g_prepassLaneActive = false;
		std::array<std::array<ClassifierCounts, kPrepassBakePaths>, kPrepassFlagSlots> g_classifierCounts;
		std::atomic<std::uint64_t> g_laneBaked{ 0 };
		std::atomic<std::uint64_t> g_laneUnavailable{ 0 };
		std::atomic<std::uint64_t> g_laneTextured{ 0 };
		std::atomic<std::uint64_t> g_laneKeptImmediate{ 0 };
		std::atomic<std::uint64_t> g_laneBlendedClaims{ 0 };

		// Stock never reads the cb2 pad before material flags.
		constexpr std::size_t kPrepassMaterialFlagsSlot = 0x60 - 0x58;
		// Landscape's pad is live, so its lane is the never-written SpecularParam2.zw.
		constexpr std::size_t kPrepassSpecularParam2Slot = 0x5F - 0x58;
		constexpr std::int32_t kLandscapeLaneComponent = 2;
		// Instanced terrain is dead; combined aliases SpecularParam2.
		constexpr std::uint32_t kLandscapeLaneExcluded = prepass_technique::kInstanced | prepass_technique::kCombined;
		constexpr std::uint64_t kLaneDiagnosticLimit = 16;
		constexpr std::uint32_t kPerGeometryConstantLevel = 2;

		// Object record textures bind from FirstSlot; RMAOS is landscape only.
		constexpr std::size_t kObjectRecordTextureCount = static_cast<std::size_t>(PrepassRecordTexture::kRmaos);

		struct PrepassLaneRequest
		{
			PrepassBakePath path;
			std::uint32_t descriptor;
			PrepassLanePayload payload;
			std::int32_t offset;  // -1 when unresolved
			bool landscape = false;
			std::uint8_t blendedClass = 0;
			// Whose record the draw holds; null for none.
			const RecordOwner* recordOwner = nullptr;
			bool neverBake = false;
			RE::BSGraphics::TextureAddressMode addressMode = RE::BSGraphics::TextureAddressMode::kWrap_S_Wrap_T;
			std::array<const RE::BSGraphics::Texture*, kObjectRecordTextureCount> textures{};
			// The landscape lane and the RMAOS that replace each layer's _s.
			std::array<std::uint16_t, kPrepassRecordLayers> layerLane{};
			std::array<const RE::BSGraphics::Texture*, kPrepassRecordLayers> layerRmaos{};
			std::array<ID3D11ShaderResourceView*, kPrepassRecordLayers> layerDisplacement{};
		};
		static_assert(sizeof(PrepassLaneRequest::layerLane) == 2 * sizeof(float));
		static_assert(render::kLandscapeDisplacementSlot.count == kPrepassRecordLayers);

		thread_local PrepassLaneRequest* t_prepassLane = nullptr;
		PrepassDrawRecord g_drawRecord;

		[[nodiscard]] std::size_t FlagSlot(PrepassDrawFlag a_flag) noexcept
		{
			return static_cast<std::size_t>(std::countr_zero(static_cast<std::uint32_t>(a_flag)));
		}

		[[nodiscard]] bool IsLandscape(std::uint32_t a_descriptor) noexcept
		{
			return (a_descriptor & prepass_technique::kLandscape) != 0;
		}

		[[nodiscard]] bool HasPrepassLane(std::uint32_t a_descriptor) noexcept
		{
			return !IsLandscape(a_descriptor) || (g_landRecords && (a_descriptor & kLandscapeLaneExcluded) == 0);
		}

		[[nodiscard]] std::int32_t PrepassLaneOffset(const RE::BSGraphics::PixelShader* a_pixel, bool a_landscape) noexcept
		{
			if (!a_pixel)
				return -1;
			// 0xFF marks a constant this variant lacks.
			if (a_landscape) {
				const auto row = static_cast<std::uint8_t>(a_pixel->constantTable[kPrepassSpecularParam2Slot]);
				return row != 0xFF ? row + kLandscapeLaneComponent : -1;
			}
			const auto flags = static_cast<std::uint8_t>(a_pixel->constantTable[kPrepassMaterialFlagsSlot]);
			return flags != 0xFF && flags >= 4 ? flags - 4 : -1;
		}

		void CountLane(bool a_baked, std::uint32_t a_descriptor, std::int32_t a_offset) noexcept
		{
			if (a_baked) {
				g_laneBaked.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			if (g_laneUnavailable.fetch_add(1, std::memory_order_relaxed) < kLaneDiagnosticLimit)
				L->warn("Prepass lane unavailable: descriptor=0x{:08X} offset={}", a_descriptor, a_offset);
		}

		[[nodiscard]] std::span<const std::byte> LaneBytes(const PrepassLaneRequest& a_request) noexcept
		{
			return a_request.landscape ? std::as_bytes(std::span(a_request.layerLane)) : std::as_bytes(std::span(&a_request.payload, 1));
		}

		void WriteLane(float* a_destination, const PrepassLaneRequest& a_request) noexcept
		{
			const auto bytes = LaneBytes(a_request);
			std::memcpy(a_destination, bytes.data(), bytes.size());
		}

		[[nodiscard]] const RE::BSGraphics::PixelShader* FindPrepassPixelShader(
			const RE::BSShader* a_shader,
			std::uint32_t a_descriptor) noexcept
		{
			RE::BSGraphics::PixelShader key;
			key.id = RE::BSDFPrePassShader::GetPixelShaderID(a_descriptor);
			auto* keyPointer = &key;
			const auto& shaders = a_shader->GetPixelShaders();
			const auto found = shaders.find(keyPointer);
			return found != shaders.end() ? *found : nullptr;
		}

		template <class Registration>
		[[nodiscard]] bool Runs(const Registration& a_registration, PrepassBakePath a_path) noexcept
		{
			return a_registration.classify && (a_path == PrepassBakePath::kCommandBuffer || a_registration.owner->IsEnabled());
		}

		[[nodiscard]] bool HasRecord(const PrepassLaneRequest& a_request) noexcept
		{
			return a_request.payload.recordId != 0 || std::ranges::any_of(a_request.layerLane, [](auto a_lane) { return a_lane != 0; });
		}

		// The first owner whose record names any layer.
		[[nodiscard]] PrepassRecord ClassifyRecord(PrepassDrawContext& a_draw, PrepassLaneRequest& a_request) noexcept
		{
			for (const auto& entry : g_recordOwners) {
				if (a_request.landscape && !entry.records.classifyLand)
					continue;
				auto record = entry.records.classify(a_draw);
				a_request.neverBake |= record.neverBake;
				if (std::ranges::any_of(record.layers, [](const auto& a_layer) { return a_layer.id != 0; })) {
					a_request.recordOwner = &entry;
					return record;
				}
			}
			return {};
		}

		// Decided with the slot writes, so the lane never claims an unbound slot.
		void ResolveRecordTextures(const PrepassRecordLayer& a_layer, PrepassDrawContext& a_draw, PrepassLaneRequest& a_request) noexcept
		{
			for (std::size_t index = 0; index < kObjectRecordTextureCount; ++index) {
				const auto* texture = a_layer.textures[index];
				const auto* renderer = texture ? texture->rendererTexture : nullptr;
				if (!renderer)
					continue;
				a_request.textures[index] = renderer;
				a_request.payload.texturesBound |= static_cast<std::uint16_t>(1u << index);
			}
			if (a_request.payload.texturesBound == 0)
				return;
			if (const auto* property = a_draw.LightingProperty(); property && property->material)
				a_request.addressMode = static_cast<const RE::BSLightingShaderMaterialBase*>(property->material)->textureClampMode;
		}

		// An id without a bindable RMAOS stays 0, so the shader never reads _s as one.
		void ResolveLandscapeLayers(const PrepassRecord& a_record, PrepassLaneRequest& a_request) noexcept
		{
			for (std::size_t layer = 0; layer < kPrepassRecordLayers; ++layer) {
				const auto& source = a_record.layers[layer];
				const auto* texture = source.Texture(PrepassRecordTexture::kRmaos);
				const auto* renderer = texture ? texture->rendererTexture : nullptr;
				if (source.id == 0 || !renderer)
					continue;
				a_request.layerLane[layer] = source.id;
				a_request.layerRmaos[layer] = renderer;
				const auto* displacement = source.Texture(PrepassRecordTexture::kDisplacement);
				if (const auto* height = displacement ? displacement->rendererTexture : nullptr) {
					a_request.layerDisplacement[layer] = reinterpret_cast<ID3D11ShaderResourceView*>(height->srView);
					a_request.layerLane[layer] |= PrepassLandscapeLane::DisplacementBit;
				}
			}
		}

		// The shadow state stops at t15; landscape draws are always immediate.
		void BindLandscapeDisplacement(const PrepassLaneRequest& a_request) noexcept
		{
			const auto& views = a_request.layerDisplacement;
			if (std::ranges::none_of(views, [](const auto* a_view) { return a_view != nullptr; }))
				return;
			if (auto* context = GetImmediateContext())
				BindDrawShaderResources(context, ShaderStage::kPixel, render::kLandscapeDisplacementSlot.first, render::kLandscapeDisplacementSlot.count, views.data());
		}

		// The next SetupMaterial rebinds the _s of every layer that quad uses.
		[[nodiscard]] bool BindLandscapeLayers(const PrepassLaneRequest& a_request) noexcept
		{
			bool bound = false;
			for (std::size_t layer = 0; layer < kPrepassRecordLayers; ++layer) {
				if (const auto* texture = a_request.layerRmaos[layer]) {
					SetPixelShaderTexture(PrepassLandscapeLane::FirstMaterialSlot + static_cast<std::uint32_t>(layer), *texture);
					bound = true;
				}
			}
			return bound;
		}

		[[nodiscard]] constexpr std::uint32_t RecordTextureSlot(std::size_t a_index, std::uint32_t a_descriptor) noexcept
		{
			if (a_index == static_cast<std::size_t>(PrepassRecordTexture::kFeatures0) && (a_descriptor & prepass_technique::kGradientRemap) != 0)
				return PrepassLaneTexture::GradientFeatures0Slot;
			return PrepassLaneTexture::FirstSlot + static_cast<std::uint32_t>(a_index);
		}

		void BindRecordTextures(const PrepassLaneRequest& a_request) noexcept
		{
			if (a_request.landscape) {
				BindLandscapeDisplacement(a_request);
				if (BindLandscapeLayers(a_request))
					g_laneTextured.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			if (a_request.payload.texturesBound == 0)
				return;
			for (std::size_t index = 0; index < kObjectRecordTextureCount; ++index) {
				if (const auto* texture = a_request.textures[index])
					SetPixelShaderTexture(RecordTextureSlot(index, a_request.descriptor), *texture, a_request.addressMode, RE::BSGraphics::TextureFilterMode::kAniso);
			}
			g_laneTextured.fetch_add(1, std::memory_order_relaxed);
		}

		// Constants persist between draws, so unused components are zeroed.
		[[nodiscard]] PrepassLaneRequest MakePrepassLaneRequest(
			RE::BSShader* a_shader,
			RE::BSRenderPass* a_pass,
			PrepassBakePath a_path) noexcept
		{
			const bool landscape = IsLandscape(a_pass->passEnum);
			PrepassLaneRequest request{
				.path = a_path,
				.descriptor = a_pass->passEnum,
				.payload = {},
				.offset = PrepassLaneOffset(FindPrepassPixelShader(a_shader, a_pass->passEnum), landscape),
				.landscape = landscape
			};
			PrepassDrawContext draw(a_pass, a_path);
			// Landscape has no flag slot; its lane carries only the layers.
			if (landscape) {
				ResolveLandscapeLayers(ClassifyRecord(draw, request), request);
				return request;
			}
			for (auto pending = g_activeFlags; pending; pending &= pending - 1) {
				const auto slot = static_cast<std::size_t>(std::countr_zero(pending));
				const auto& registration = g_flagClassifiers[slot];
				if (!Runs(registration, a_path))
					continue;
				const bool flagged = registration.classify(draw);
				if (telemetry::pump::Enabled()) {
					auto& counts = g_classifierCounts[slot][static_cast<std::size_t>(a_path)];
					counts.classified.fetch_add(1, std::memory_order_relaxed);
					counts.flagged.fetch_add(flagged ? 1u : 0u, std::memory_order_relaxed);
				}
				if (flagged)
					request.payload.flags |= 1u << slot;
			}
			if (Runs(g_actorClassifier, a_path))
				request.payload.actorSlot = g_actorClassifier.classify(draw);
			const bool grass = (request.descriptor & prepass_technique::kGrass) != 0;
			if (grass && a_path == PrepassBakePath::kImmediate && g_grassClassifier.classify && g_grassClassifier.owner->IsEnabled())
				request.payload.scalarBits = std::bit_cast<std::uint32_t>(g_grassClassifier.classify(draw));
			// A record describes the material, so it is reported even while disabled.
			const auto record = ClassifyRecord(draw, request);
			request.payload.recordId = record.Object().id;
			// A record draw switches shaders, so it never bakes.
			if (!HasRecord(request) || a_path == PrepassBakePath::kCommandBuffer)
				return request;
			ResolveRecordTextures(record.Object(), draw, request);
			if (record.blendedClass != 0 && (request.descriptor & prepass_technique::kBlend) != 0 && request.recordOwner->owner->IsEnabled()) {
				request.blendedClass = record.blendedClass;
				request.payload.flags |= PrepassLaneFlag::BlendedClass;
			}
			if (const auto* property = grass ? nullptr : draw.LightingProperty())
				request.payload.scalarBits = std::bit_cast<std::uint32_t>(property->emitColorScale);
			return request;
		}

		// Each runtime inlines the other's write point: NG/AE map, OG flush.
		struct PrepassSetupGeometryHook
		{
			static constexpr std::size_t size = 0x07;

			static void thunk(
				RE::BSShader* a_self,
				RE::BSRenderPass* a_pass)
			{
				if (!g_prepassLaneActive || !a_pass || !HasPrepassLane(a_pass->passEnum)) {
					SetPrepassBlendedClass(0);
					func(a_self, a_pass);
					return;
				}
				auto request = MakePrepassLaneRequest(a_self, a_pass, PrepassBakePath::kImmediate);
				SetPrepassBlendedClass(request.blendedClass);
				if (request.blendedClass != 0)
					g_laneBlendedClaims.fetch_add(1, std::memory_order_relaxed);
				if (HasRecord(request) && request.recordOwner->records.variant && request.recordOwner->owner->IsEnabled())
					BindShaderVariant(request.recordOwner->records.variant);
				{
					const util::ScopedValue scope{ t_prepassLane, &request };
					func(a_self, a_pass);
				}
				BindRecordTextures(request);
				const auto* displacement = request.textures[static_cast<std::size_t>(PrepassRecordTexture::kDisplacement)];
				g_drawRecord = { request.payload.recordId, displacement ? reinterpret_cast<ID3D11ShaderResourceView*>(displacement->srView) : nullptr };
			}

			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Later draws may skip technique or geometry setup; end it here.
		void EndRecordDraw(RE::BSShader*, RE::BSRenderPass*) noexcept
		{
			g_drawRecord = {};
			BindShaderVariant(nullptr);
		}

		void WriteImmediateLane(const RE::BSGraphics::ConstantGroup* a_group) noexcept
		{
			const auto* request = t_prepassLane;
			if (!request || request->path != PrepassBakePath::kImmediate)
				return;
			const bool fits = request->offset >= 0 && a_group && a_group->data;
			if (fits)
				WriteLane(a_group->data + request->offset, *request);
			CountLane(fits, request->descriptor, request->offset);
		}

		struct PixelConstantMapHook
		{
			static RE::BSGraphics::ConstantGroup* thunk(
				RE::BSGraphics::Renderer* a_renderer,
				RE::BSGraphics::PixelShader* a_pixel,
				std::uint32_t a_level)
			{
				auto* group = func(a_renderer, a_pixel, a_level);
				if (a_level == kPerGeometryConstantLevel)
					WriteImmediateLane(group);
				return group;
			}

			static inline REL::Relocation<decltype(thunk)> func;
		};

		// OG-only: its unmap runs after SetupGeometry fills cb2.
		struct ConstantGroupFlushHook
		{
			static void thunk(
				RE::BSGraphics::Renderer* a_renderer,
				RE::BSGraphics::ConstantGroup* a_vertex,
				RE::BSGraphics::ConstantGroup* a_pixel)
			{
				WriteImmediateLane(a_pixel);
				func(a_renderer, a_vertex, a_pixel);
			}

			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The record is immutable once baked, so write before the copy.
		struct PrepassCreateCommandBufferHook
		{
			static std::byte* thunk(
				RE::BSShader* a_self,
				RE::BSRenderPass* a_pass)
			{
				// The engine never bakes landscape.
				if (!g_prepassLaneActive || !a_pass || IsLandscape(a_pass->passEnum))
					return func(a_self, a_pass);
				auto request = MakePrepassLaneRequest(a_self, a_pass, PrepassBakePath::kCommandBuffer);
				if (HasRecord(request) || request.neverBake) {
					// The engine's own exclusion result: no buffer, the draw stays immediate.
					g_laneKeptImmediate.fetch_add(1, std::memory_order_relaxed);
					return nullptr;
				}
				const util::ScopedValue scope{ t_prepassLane, &request };
				return func(a_self, a_pass);
			}

			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct BuildCommandBufferHook
		{
			static std::byte* thunk(
				RE::BSShader* a_self,
				RE::BSShader::BuildCommandBufferParam& a_param)
			{
				if (const auto* request = t_prepassLane; request && request->path == PrepassBakePath::kCommandBuffer) {
					const auto dwords = LaneBytes(*request).size() / sizeof(float);
					const bool fits = request->offset >= 0 && a_param.pixelConstants &&
					                  static_cast<std::uint32_t>(request->offset) + dwords <= a_param.pixelRegisters * 4;
					if (fits)
						WriteLane(a_param.pixelConstants + request->offset, *request);
					CountLane(fits, request->descriptor, request->offset);
				}
				return func(a_self, a_param);
			}

			static inline REL::Relocation<decltype(thunk)> func;
		};

		[[nodiscard]] bool InstallLaneHooks()
		{
			static const bool installed =
				TryPatch(
					L, "BSDFPrePassShader SetupGeometry lane",
					[] { stl::write_vfunc<RE::BSDFPrePassShader, PrepassSetupGeometryHook>(); }) &&
				TryPatch(
					L, "immediate pixel constants lane",
					[] {
						if (REX::FModule::IsRuntimeOG())
							stl::detour_thunk<ConstantGroupFlushHook>(RE::ID::BSGraphics::Renderer::FlushConstantGroup);
						else
							stl::detour_thunk<PixelConstantMapHook>(RE::ID::BSGraphics::Renderer::GetShaderConstantGroupPS);
					}) &&
				TryPatch(
					L, "BSDFPrePassShader command-buffer creator lane",
					[] { stl::detour_thunk<PrepassCreateCommandBufferHook>(RE::ID::BSDFPrePassShader::CreateCommandBuffer); }) &&
				TryPatch(
					L, "command-buffer builder lane",
					[] { stl::detour_thunk<BuildCommandBufferHook>(RE::ID::BSShader::BuildCommandBuffer); });
			return installed;
		}
	}

	bool RegisterPrepassDrawClassifier(Feature& a_owner, PrepassDrawFlag a_flag, PrepassDrawClassifier a_classifier)
	{
		const auto bits = static_cast<std::uint32_t>(a_flag);
		if (!InstallLaneHooks() || !a_classifier || !std::has_single_bit(bits))
			return false;
		auto& slot = g_flagClassifiers[FlagSlot(a_flag)];
		if (slot.classify)
			return false;
		slot = { a_classifier, &a_owner };
		g_activeFlags |= bits;
		g_prepassLaneActive = true;
		return true;
	}

	bool PrepassDrawContext::HasExtraTargets() const noexcept
	{
		return path == PrepassBakePath::kCommandBuffer || PrepassTargetsOpen();
	}

	bool RegisterPrepassRecordClassifier(Feature& a_owner, const PrepassRecordOwner& a_records)
	{
		if (!InstallLaneHooks() || !a_records.classify)
			return false;
		if (g_recordOwners.empty())
			ObserveShaderGeometry(ShaderInjectionTarget::kDeferredPrepass, { nullptr, &EndRecordDraw });
		g_recordOwners.push_back({ a_records, &a_owner });
		g_landRecords |= a_records.classifyLand != nullptr;
		g_prepassLaneActive = true;
		return true;
	}

	bool RegisterPrepassGrassClassifier(Feature& a_owner, PrepassGrassClassifier a_classifier)
	{
		if (!InstallLaneHooks() || !a_classifier || g_grassClassifier.classify)
			return false;
		g_grassClassifier = { a_classifier, &a_owner };
		g_prepassLaneActive = true;
		return true;
	}

	bool RegisterPrepassActorClassifier(Feature& a_owner, PrepassActorClassifier a_classifier)
	{
		if (!InstallLaneHooks() || !a_classifier || g_actorClassifier.classify)
			return false;
		g_actorClassifier = { a_classifier, &a_owner };
		g_prepassLaneActive = true;
		return true;
	}

	std::uint16_t ClassifyPrepassLand(const RE::BGSTextureSet& a_set, RE::NiPointer<RE::NiTexture>& a_rmaos)
	{
		for (const auto& entry : g_recordOwners) {
			if (const auto id = entry.records.classifyLand ? entry.records.classifyLand(a_set, a_rmaos) : std::uint16_t{})
				return id;
		}
		return 0;
	}

	PrepassDrawRecord GetPrepassDrawRecord() noexcept
	{
		return g_drawRecord;
	}

	PrepassLaneStats GetPrepassLaneStats() noexcept
	{
		return {
			g_laneBaked.load(std::memory_order_relaxed), g_laneUnavailable.load(std::memory_order_relaxed),
			g_laneTextured.load(std::memory_order_relaxed), g_laneKeptImmediate.load(std::memory_order_relaxed),
			g_laneBlendedClaims.load(std::memory_order_relaxed)
		};
	}

	PrepassClassifierStats GetPrepassClassifierStats(PrepassDrawFlag a_flag, PrepassBakePath a_path) noexcept
	{
		const auto& counts = g_classifierCounts[FlagSlot(a_flag)][static_cast<std::size_t>(a_path)];
		return { counts.classified.load(std::memory_order_relaxed), counts.flagged.load(std::memory_order_relaxed) };
	}

	void WritePrepassLaneTelemetry(telemetry::Sink& a_sink, PrepassDrawFlag a_flag, std::string_view a_flagged)
	{
		const auto records = GetPrepassClassifierStats(a_flag, PrepassBakePath::kCommandBuffer);
		const auto immediate = GetPrepassClassifierStats(a_flag, PrepassBakePath::kImmediate);
		const auto lanes = GetPrepassLaneStats();
		a_sink
			.Field("records", records.classified)
			.Field(std::format("{}_records", a_flagged), records.flagged)
			.Field("immediate_draws", immediate.classified)
			.Field(std::format("{}_immediate_draws", a_flagged), immediate.flagged)
			.Field("lanes_baked", lanes.baked)
			.Field("lanes_unavailable", lanes.unavailable);
	}
}
