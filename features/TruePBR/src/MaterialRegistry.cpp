#include "MaterialRegistry.h"

#include "../../../package/Shaders/FO4/PrepassRecordId.h"
#include "Format/PbrValidation.h"
#include "Materials/CanonicalName.h"

namespace cs::features::true_pbr
{
	std::optional<std::string> CanonicalName(std::string_view a_path)
	{
		return materials::CanonicalName(a_path, "materials\\");
	}

	MaterialRegistry::MaterialRegistry() :
		materials::MaterialRegistry<PbrMaterial>(PrepassRecordId::TruePBRFirst, PrepassRecordId::TruePBRLast)
	{}

	std::expected<Ingested, Rejection> MaterialRegistry::Ingest(std::string_view a_canonicalName, PbrMaterial a_material)
	{
		auto validation = Normalize(a_material);
		if (!validation.errors.empty())
			return std::unexpected(Rejection{ std::move(validation.errors) });
		const auto published = Publish(a_canonicalName, std::move(a_material));
		if (!published.record)
			return std::unexpected(Rejection{ { "Material record table is full." } });
		return Ingested{ published.record, published.outcome, std::move(validation.warnings) };
	}

	MaterialRegistry& Records()
	{
		static MaterialRegistry registry;
		return registry;
	}
}
