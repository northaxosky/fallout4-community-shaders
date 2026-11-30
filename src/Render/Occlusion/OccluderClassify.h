#pragma once

#include "Render/Occlusion/OccluderBatch.h"

namespace RE
{
	class BSGeometry;
	class BSLightingShaderProperty;
}

namespace cs::engine
{
	enum class OccluderVerdictKind : std::uint8_t
	{
		// The engine or our policy never draws it.
		kReject,
		// Accepted, but the engine draws it; batch.fallback says why.
		kFallback,
		// Batchable; batch.record draws it.
		kRecord,
		// A property that does not share the lighting builder; the engine always draws it.
		kEngineOnly
	};

	struct OccluderVerdict
	{
		OccluderVerdictKind kind = OccluderVerdictKind::kEngineOnly;
		OccluderReject reject = OccluderReject::kSkinned;
		BatchOutcome batch;
	};

	// The one occluder classifier. A null a_property is a non-lighting property.
	[[nodiscard]] OccluderVerdict ClassifyOccluder(
		const RE::BSLightingShaderProperty* a_property,
		RE::BSGeometry& a_geometry,
		const OccluderPolicy& a_policy);
}
