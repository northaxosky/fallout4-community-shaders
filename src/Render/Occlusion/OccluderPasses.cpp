#include "Render/Occlusion/OccluderPasses.h"

#include "Render/Occlusion/OccluderBatch.h"
#include "Render/Occlusion/OccluderClassify.h"
#include "Render/Occlusion/OccluderWalk.h"
#include "Render/RendererContext.h"
#include "Telemetry/Telemetry.h"

#include <cstdint>

namespace cs::engine
{
	namespace
	{
		using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;

		using UtilityFlag = RE::BSUtilityShader::Flags;

		// BSGeometry::type that the stock builder gives extra technique bits.
		constexpr std::uint8_t kGeometryType15 = 15;
		constexpr std::uint8_t kTreeAnimPassType = 11;
		constexpr std::uint8_t kVatsPassType = 21;

		// Names the stock builder condition that upstream's predicate does not share.
		[[nodiscard]] OwnBuildReason ClassifyStockRejection(
			const RE::BSLightingShaderProperty& a_property,
			const RE::BSGeometry& a_geometry) noexcept
		{
			if (a_property.flags.any(ShaderFlag::kMultiTextureLandscape))
				return OwnBuildReason::kLandscape;
			if (const auto* alpha = a_geometry.GetAlphaProperty(); alpha && alpha->GetAlphaBlending())
				return OwnBuildReason::kAlphaBlended;
			if (a_property.flags.none(ShaderFlag::kCastShadows))
				return OwnBuildReason::kNotCasting;
			return OwnBuildReason::kOther;
		}

		// Mirrors the stock else-branch for rejected pass lists; reuses the built list.
		RE::BSShaderProperty::RenderPassArray* BuildOcclusionPasses(
			RE::BSLightingShaderProperty& a_property,
			RE::BSGeometry& a_geometry,
			const RE::BSShaderAccumulator& a_accumulator,
			bool& a_created)
		{
			auto* shader = RE::BSUtilityShader::GetSingleton();
			if (!shader || a_accumulator.depthPassIndex >= std::size(a_property.depthMapRenderPassListA))
				return nullptr;
			auto& list = a_property.depthMapRenderPassListA[a_accumulator.depthPassIndex];
			const auto technique = OcclusionTechnique(a_property, a_geometry);

			// FO4: stock reads the mesh LOD level only when this geometry flag is set.
			auto lodMode = kDefaultLodMode;
			if (a_geometry.HasFlag(RE::NiAVObject::Flag::kMeshLOD) && a_property.fadeNode)
				lodMode = a_property.fadeNode->currentMeshLODLevel;

			if (list.passList) {
				if (list.passList->passEnum != technique)
					return nullptr;
				list.passList->lodMode = lodMode;
				return &list;
			}

			auto* pass = list.Add(shader, &a_property, &a_geometry, technique, 0, nullptr, nullptr, nullptr, nullptr);
			if (!pass)
				return nullptr;
			// A new pass has no command buffer to release first.
			pass->commandBuffer = shader->CreateCommandBuffer(pass);
			pass->lodMode = lodMode;
			if (a_property.flags.any(ShaderFlag::kTreeAnim))
				pass->passType = kTreeAnimPassType;
			else if (a_property.flags.any(ShaderFlag::kVATSTarget))
				pass->passType = kVatsPassType;
			a_created = true;
			return &list;
		}

		struct LightingShaderProperty_OcclusionPasses
		{
			static RE::BSShaderProperty::RenderPassArray* thunk(
				RE::BSLightingShaderProperty* a_property,
				RE::BSGeometry* a_geometry,
				std::uint32_t a_renderMode,
				RE::BSShaderAccumulator* a_accumulator)
			{
				const auto* capture = GetActiveCapture(a_accumulator);
				if (!capture)
					return func(a_property, a_geometry, a_renderMode, a_accumulator);

				const ScopedCaptureTimer timer{ GetCaptureTimings().passes };
				auto& stats = GetOccluderStats();
				const bool counting = telemetry::pump::Enabled();
				// Only the class bisect needs more than the reject test.
				const bool validating = ValidatingBatch();
				const auto verdict = ClassifyOccluder(a_property, *a_geometry, capture->occluders, validating ? ClassifyStage::kFull : ClassifyStage::kRejectOnly);
				if (verdict.kind == OccluderVerdictKind::kReject) {
					if (counting)
						stats.rejected[static_cast<std::size_t>(verdict.reject)].fetch_add(1, std::memory_order_relaxed);
					return nullptr;
				}
				if (counting)
					stats.accepted.fetch_add(1, std::memory_order_relaxed);

				// Class bisecting drops the other classes from every validation capture.
				if (validating && verdict.kind == OccluderVerdictKind::kRecord && !(BatchClassMask() & 1u << static_cast<unsigned>(verdict.batch.batchClass)))
					return nullptr;
				NoteReached(*a_geometry);

				auto* passes = func(a_property, a_geometry, a_renderMode, a_accumulator);
				if (passes) {
					if (counting)
						stats.delegated.fetch_add(1, std::memory_order_relaxed);
					return passes;
				}

				bool created = false;
				passes = BuildOcclusionPasses(*a_property, *a_geometry, *a_accumulator, created);
				if (!passes) {
					if (counting)
						stats.stockOnly.fetch_add(1, std::memory_order_relaxed);
					return nullptr;
				}
				if (counting) {
					stats.ownBuilt[static_cast<std::size_t>(ClassifyStockRejection(*a_property, *a_geometry))].fetch_add(1, std::memory_order_relaxed);
					if (created)
						stats.ownNew.fetch_add(1, std::memory_order_relaxed);
				}
				return passes;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// FO4: the utility depth technique selects a raster bias Skyrim leaves off.
		struct UtilityShader_SetupTechnique
		{
			static bool thunk(RE::BSUtilityShader* a_shader, std::uint32_t a_currentPass)
			{
				const bool result = func(a_shader, a_currentPass);
				if (result && GetActiveCaptureOnWalkThread()) {
					if (auto* context = GetActiveContext()) {
						auto& state = context->shadowState;
						if (state.rasterStateDepthBiasMode.get() != RE::BSGraphics::RasterStateDepthBiasMode::kNone) {
							state.rasterStateDepthBiasMode = RE::BSGraphics::RasterStateDepthBiasMode::kNone;
							state.stateUpdateFlags |= static_cast<std::uint32_t>(RE::BSGraphics::ShaderFlags::DIRTY_RASTERIZER_STATE);
						}
					}
				}
				return result;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Other property types; the lighting builder classifies its own geometry.
		struct RegisterOcclusionMap_Hook
		{
			static bool thunk(RE::BSShaderAccumulator* a_accumulator, RE::BSGeometry* a_geometry, RE::BSShaderProperty* a_property)
			{
				const auto* capture = GetActiveCapture(a_accumulator);
				if (!capture || !a_geometry || !a_property || !walk::gate::OcclusionRegisters(*a_property) ||
					netimmerse_cast<RE::BSLightingShaderProperty*>(a_property))
					return func(a_accumulator, a_geometry, a_property);
				// The stock function always reports success.
				if (ClassifyOccluder(a_property, *a_geometry, capture->occluders, ClassifyStage::kRejectOnly).kind == OccluderVerdictKind::kReject)
					return true;
				NoteReached(*a_geometry);
				return func(a_accumulator, a_geometry, a_property);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	// The stock technique for the occlusion mode, from the same inputs.
	std::uint32_t OcclusionTechnique(
		const RE::BSLightingShaderProperty& a_property,
		RE::BSGeometry& a_geometry)
	{
		REX::TEnumSet<UtilityFlag, std::uint32_t> technique{ static_cast<UtilityFlag>(a_property.DetermineUtilityShaderDecl()) };
		// Landscape decl carries a land bit whose utility permutation has no code.
		if (a_property.flags.any(ShaderFlag::kMultiTextureLandscape))
			technique.reset(UtilityFlag::kLandscape);

		if (a_geometry.type == kGeometryType15) {
			technique.set(UtilityFlag::kCombined, UtilityFlag::kEye);
			if (a_property.flags.any(ShaderFlag::kAlphaTest))
				technique.set(UtilityFlag::kAlphaTest);
		} else if (a_geometry.IsBSMergeInstancedTriShape()) {
			technique.set(UtilityFlag::kInstanced, UtilityFlag::kCombined);
		}

		technique.set(UtilityFlag::kRenderShadowMap, UtilityFlag::kRenderShadowMapClamped);
		if (const auto* alpha = a_geometry.GetAlphaProperty(); alpha && alpha->GetAlphaTesting())
			technique.set(UtilityFlag::kAlphaTest);
		if (a_property.effectData && a_property.effectData->blockOutTexture)
			technique.set(UtilityFlag::kAdditionalAlphaMask);
		return technique.underlying();
	}

	HookInstall InstallOccluderPassHook()
	{
		stl::write_vfunc<kOcclusionPassesSlot, LightingShaderProperty_OcclusionPasses>(RE::VTABLE::BSLightingShaderProperty[0]);
		return ReportHookInstall<LightingShaderProperty_OcclusionPasses>("BSLightingShaderProperty vslot 44 (GetRenderPasses_ShadowMapOrMask)");
	}

	HookInstall InstallOccluderRegisterHook()
	{
		auto install = InstallDetourHook<RegisterOcclusionMap_Hook>(RE::ID::BSShaderAccumulator::RegisterObject_OcclusionMap, "BSShaderAccumulator::RegisterObject_OcclusionMap");
		install.required = false;
		return install;
	}

	HookInstall InstallOccluderDepthBiasHook()
	{
		return InstallDetourHook<UtilityShader_SetupTechnique>(RE::ID::BSUtilityShader::SetupTechnique, "BSUtilityShader::SetupTechnique");
	}
}
