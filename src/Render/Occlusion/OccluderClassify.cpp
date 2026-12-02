#include "Render/Occlusion/OccluderClassify.h"

#include "Render/Occlusion/OccluderPasses.h"

#include <optional>

namespace cs::engine
{
	namespace
	{
		using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;
		using BsxFlag = RE::BSXFlags::Flag;

		[[nodiscard]] OccluderVerdict Rejected(OccluderReject a_reason) noexcept
		{
			return { .kind = OccluderVerdictKind::kReject, .reject = a_reason };
		}

		[[nodiscard]] const RE::NiAVObject* OwnerRoot(const RE::NiAVObject& a_object) noexcept
		{
			for (const RE::NiAVObject* node = &a_object; node; node = node->parent) {
				if (node->userData)
					return node;
			}
			return nullptr;
		}

		[[nodiscard]] bool BsxAny(const RE::NiAVObject& a_root, auto... a_flags)
		{
			static const RE::BSFixedString bsxKey{ "BSX" };
			const auto* bsx = a_root.GetExtraData<RE::BSXFlags>(bsxKey);
			return bsx && bsx->GetFlags().any(a_flags...);
		}

		// Whether a property builds occlusion passes; the base builder returns none.
		[[nodiscard]] bool BuildsOcclusionPasses(const RE::BSShaderProperty& a_property) noexcept
		{
			static const auto stub = reinterpret_cast<const std::uintptr_t*>(
				REL::Relocation<std::uintptr_t>{ RE::VTABLE::BSShaderProperty[0] }.address())[kOcclusionPassesSlot];
			return (*reinterpret_cast<const std::uintptr_t* const*>(&a_property))[kOcclusionPassesSlot] != stub;
		}

		[[nodiscard]] std::optional<OccluderReject> RejectOwner(const RE::BSGeometry& a_geometry) noexcept
		{
			const auto* owner = OwnerOf(a_geometry);
			return owner && NeverOccludes(*owner) ? std::optional{ OccluderReject::kActor } : std::nullopt;
		}

		[[nodiscard]] std::optional<OccluderReject> RejectLighting(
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
			if (a_policy.BelowGrid(a_geometry.worldBound))
				return OccluderReject::kBelowGrid;
			if (const auto owner = RejectOwner(a_geometry))
				return owner;

			const RE::BSFadeNode* fadeNode = nullptr;
			for (RE::NiNode* parent = a_geometry.parent; parent && !fadeNode; parent = parent->parent)
				fadeNode = parent->IsFadeNode();
			// FO4: only the REFR's root fade node carries userData, never leaf geometry.
			if (fadeNode && fadeNode->userData &&
				BsxAny(*fadeNode, BsxFlag::kRagdoll, BsxFlag::kDynamic, BsxFlag::kAddon, BsxFlag::kNeedsTransformUpdate,
					BsxFlag::kMagicShaderParticles, BsxFlag::kLights, BsxFlag::kBreakable, BsxFlag::kSearchedBreakable))
				return OccluderReject::kBsx;
			return std::nullopt;
		}

		// Engine-animated transforms change without a scene event.
		[[nodiscard]] bool MovesUnseen(const RE::BSGeometry& a_geometry)
		{
			for (const RE::NiAVObject* node = &a_geometry; node; node = node->parent) {
				if (node->controllers)
					return true;
				if (node->userData)
					return BsxAny(*node, BsxFlag::kAnimated, BsxFlag::kArticulated);
			}
			return false;
		}
	}

	const RE::TESObjectREFR* OwnerOf(const RE::NiAVObject& a_object) noexcept
	{
		const auto* root = OwnerRoot(a_object);
		return root ? reinterpret_cast<const RE::TESObjectREFR*>(root->userData) : nullptr;
	}

	bool NeverOccludes(const RE::TESObjectREFR& a_ref) noexcept
	{
		// Actors move every frame; accumulated probes would smear their parts.
		return a_ref.GetFormType() == RE::ENUM_FORM_ID::kACHR;
	}

	OccluderVerdict ClassifyOccluder(
		const RE::BSShaderProperty* a_property,
		RE::BSGeometry& a_geometry,
		const OccluderPolicy& a_policy,
		ClassifyStage a_stage)
	{
		const auto* lighting = netimmerse_cast<const RE::BSLightingShaderProperty*>(a_property);
		if (!lighting && !(a_property && BuildsOcclusionPasses(*a_property)))
			return Rejected(OccluderReject::kNoPasses);
		if (const auto reject = lighting ? RejectLighting(*lighting, a_geometry, a_policy) : RejectOwner(a_geometry))
			return Rejected(*reject);
		OccluderVerdict verdict;
		if (!lighting || a_stage == ClassifyStage::kRejectOnly)
			return verdict;
		verdict.kind = OccluderVerdictKind::kFallback;
		if (MovesUnseen(a_geometry)) {
			verdict.batch.fallback = BatchFallback::kMoving;
			return verdict;
		}
		verdict.batch = ClassifyBatchable(*lighting, a_geometry, OcclusionTechnique(*lighting, a_geometry));
		if (!verdict.batch.fallback)
			verdict.kind = OccluderVerdictKind::kRecord;
		return verdict;
	}
}
