#include "Render/Occlusion/OccluderClassify.h"

#include "Render/Occlusion/OccluderPasses.h"

#include <optional>

namespace cs::engine
{
	namespace
	{
		using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;

		[[nodiscard]] std::optional<OccluderReject> RejectOccluder(
			const RE::BSLightingShaderProperty& a_property,
			const RE::BSGeometry& a_geometry,
			const OccluderPolicy& a_policy)
		{
			// FO4: the engine rejects skinned geometry before this builder runs.
			if (a_property.flags.any(ShaderFlag::kSkinned) && a_property.flags.none(ShaderFlag::kTreeAnim))
				return OccluderReject::kSkinned;

			const bool validOccluder = a_property.flags.any(ShaderFlag::kZBufferWrite) &&
			                           a_property.flags.none(
										   ShaderFlag::kRefraction,
										   ShaderFlag::kTempRefraction,
										   ShaderFlag::kLODLandscape,
										   ShaderFlag::kEyeReflect,
										   ShaderFlag::kDecal,
										   ShaderFlag::kDynamicDecal);
			if (!validOccluder)
				return OccluderReject::kFlags;
			if (!(a_geometry.worldBound.fRadius > a_policy.minOccluderRadius))
				return OccluderReject::kRadius;

			// Only occluders above a probe lie on its ray to the sky
			if (a_geometry.worldBound.center.z + a_geometry.worldBound.fRadius < a_policy.probeGridBottomZ - a_policy.belowGridMargin)
				return OccluderReject::kBelowGrid;

			RE::BSFadeNode* fadeNode = nullptr;
			for (RE::NiNode* parent = a_geometry.parent; parent && !fadeNode; parent = parent->parent)
				fadeNode = parent->IsFadeNode();

			// FO4: only the REFR's root fade node carries userData, never leaf geometry.
			if (!fadeNode || !fadeNode->userData)
				return std::nullopt;

			static const RE::BSFixedString bsxKey{ "BSX" };
			if (const auto* bsx = fadeNode->GetExtraData<RE::BSXFlags>(bsxKey)) {
				using Flag = RE::BSXFlags::Flag;
				if (bsx->GetFlags().any(
						Flag::kRagdoll,
						Flag::kDynamic,
						Flag::kAddon,
						Flag::kNeedsTransformUpdate,
						Flag::kMagicShaderParticles,
						Flag::kLights,
						Flag::kBreakable,
						Flag::kSearchedBreakable))
					return OccluderReject::kBsx;
			}
			return std::nullopt;
		}
	}

	OccluderVerdict ClassifyOccluder(
		const RE::BSLightingShaderProperty* a_property,
		RE::BSGeometry& a_geometry,
		const OccluderPolicy& a_policy)
	{
		OccluderVerdict verdict;
		if (!a_property)
			return verdict;
		if (const auto reject = RejectOccluder(*a_property, a_geometry, a_policy)) {
			verdict.kind = OccluderVerdictKind::kReject;
			verdict.reject = *reject;
			return verdict;
		}
		verdict.batch = ClassifyBatchable(*a_property, a_geometry, OcclusionTechnique(*a_property, a_geometry));
		verdict.kind = verdict.batch.fallback ? OccluderVerdictKind::kFallback : OccluderVerdictKind::kRecord;
		return verdict;
	}
}
