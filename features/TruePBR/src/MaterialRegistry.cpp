#include "MaterialRegistry.h"

#include "../../../package/Shaders/FO4/PrepassRecordId.h"
#include "Format/PbrValidation.h"
#include "Materials/CanonicalName.h"

namespace cs::features::true_pbr
{
	namespace
	{
		// The first ids go to any record: a live edit can then add lobes.
		constexpr materials::OverflowIds kOverflow{ PrepassRecordId::TruePBROverflowFirst, PrepassRecordId::TruePBROverflowLast, 8192 };

		// Grass turns thin whatever the file says, so its weights count too.
		bool IsPlain(const PbrMaterial& a_material)
		{
			constexpr auto defaults = DefaultParameters();
			constexpr auto front = ParameterIndex("thinSurfaceSpecularWeight");
			constexpr auto back = ParameterIndex("thinSurfaceBackSpecularWeight");
			static_assert(defaults[front] == defaults[back], "PackLobes shades both faces with one weight");
			return a_material.featureFlags == 0 && !a_material.tree &&
			       a_material.parameters[front] == defaults[front] && a_material.parameters[back] == defaults[back];
		}
	}

	std::optional<std::string> CanonicalName(std::string_view a_path)
	{
		return materials::CanonicalName(a_path, "materials\\");
	}

	MaterialRegistry::MaterialRegistry() :
		materials::MaterialRegistry<PbrMaterial>(PrepassRecordId::TruePBRFirst, PrepassRecordId::TruePBRLast, kOverflow)
	{}

	std::expected<Ingested, Rejection> MaterialRegistry::Ingest(std::string_view a_canonicalName, PbrMaterial a_material)
	{
		auto validation = Normalize(a_material);
		if (!validation.errors.empty())
			return std::unexpected(Rejection{ std::move(validation.errors) });
		const bool plain = IsPlain(a_material);
		const auto published = Publish(a_canonicalName, std::move(a_material), plain);
		return Ingested{ published.record, published.outcome, std::move(validation.warnings) };
	}

	MaterialRegistry& Records()
	{
		static MaterialRegistry registry;
		return registry;
	}
}
