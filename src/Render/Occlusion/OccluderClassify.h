#pragma once

#include "Render/Occlusion/OccluderBatch.h"

namespace RE
{
	class BSGeometry;
	class BSShaderProperty;
	class NiAVObject;
	class TESObjectREFR;
}

namespace cs::engine
{
	// RegisterObject_OcclusionMap builds every property's passes through it.
	inline constexpr std::size_t kOcclusionPassesSlot = 44;

	enum class OccluderVerdictKind : std::uint8_t
	{
		// The engine or our policy never draws it.
		kReject,
		// Accepted, but the engine draws it; batch.fallback says why.
		kFallback,
		// Batchable; batch.record draws it.
		kRecord,
		// A non-lighting property; the engine always draws it.
		kEngineOnly
	};

	struct OccluderVerdict
	{
		OccluderVerdictKind kind = OccluderVerdictKind::kEngineOnly;
		OccluderReject reject = OccluderReject::kSkinned;
		BatchOutcome batch;
	};

	enum class ClassifyStage : std::uint8_t
	{
		// Reject test only; accepted occluders report kEngineOnly.
		kRejectOnly,
		kFull
	};

	// FO4: a reference's 3D root carries it in userData; null for cell art.
	[[nodiscard]] const RE::TESObjectREFR* OwnerOf(const RE::NiAVObject& a_object) noexcept;

	// Whether a reference's geometry never occludes, whatever its flags.
	[[nodiscard]] bool NeverOccludes(const RE::TESObjectREFR& a_ref) noexcept;

	// The occluder rules for every property type a capture registers.
	[[nodiscard]] OccluderVerdict ClassifyOccluder(
		const RE::BSShaderProperty* a_property,
		RE::BSGeometry& a_geometry,
		const OccluderPolicy& a_policy,
		ClassifyStage a_stage);
}
