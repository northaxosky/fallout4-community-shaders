#pragma once

#include "Format/PbrMaterial.h"
#include "Materials/MaterialRegistry.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cs::features::true_pbr
{
	using materials::IngestOutcome;
	using materials::RecordId;
	using MaterialRecord = materials::MaterialRecord<PbrMaterial>;

	// True while the PBR prepass shades this frame; render thread only.
	using ShadingEnabled = bool (*)() noexcept;

	// Anchors on the first materials\ component; nullopt without one.
	[[nodiscard]] std::optional<std::string> CanonicalName(std::string_view a_path);

	struct Ingested
	{
		const MaterialRecord* record;  // null when no id is left
		IngestOutcome outcome;
		std::vector<std::string> warnings;
	};

	struct Rejection
	{
		std::vector<std::string> errors;
	};

	class MaterialRegistry : public materials::MaterialRegistry<PbrMaterial>
	{
	public:
		MaterialRegistry();

		// Normalizes the material first, outside the lock.
		[[nodiscard]] std::expected<Ingested, Rejection> Ingest(std::string_view a_canonicalName, PbrMaterial a_material);
	};

	[[nodiscard]] MaterialRegistry& Records();
}
