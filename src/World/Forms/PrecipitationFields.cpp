#include "World/Forms/FormField.h"

#include "RE/B/BGSShaderParticleGeometryData.h"

#include <limits>

namespace cs::forms
{
	namespace
	{
		std::vector<FormField> ParticleRows()
		{
			using Data = RE::BGSShaderParticleGeometryData;
			using Row = Rows<Data>;
			constexpr std::int64_t kMaxBox = std::numeric_limits<std::uint32_t>::max();
			std::vector<FormField> rows{
				// The game loads at least 1 and draws at most 40 passes.
				Row::Number({ "density", "Particle Density" }, [](Data& a_form) -> auto& { return a_form.data[Data::kParticleDensity].f; }, { 1.0f, 40.0f }, { 1.0f }),
				Row::Integer<std::uint32_t>({ "box_size", "Box Size", "The area around you that it fills." }, [](Data& a_form) -> auto& { return a_form.data[Data::kBoxSize].u; }, { 1, 10000 }, { 1, kMaxBox })
			};
			for (auto& row : rows)
				row.refresh = Refresh::kParts;
			return rows;
		}
	}

	const FormType& Precipitation()
	{
		static const FormType type{
			.section = "precipitation",
			.name = "Precipitation",
			.formType = RE::BGSShaderParticleGeometryData::FORM_ID,
			.fields = ParticleRows()
		};
		return type;
	}
}
