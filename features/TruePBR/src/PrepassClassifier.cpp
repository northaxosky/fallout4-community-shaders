#include "PrepassClassifier.h"

#include "../Shaders/FO4/TruePBR/Record.h"
#include "MaterialTags.h"
#include "Render/PrepassLane.h"

#include "RE/B/BSLightingShaderProperty.h"

namespace cs::features::true_pbr
{
	namespace
	{
		engine::PrepassRecord ClassifyRecord(engine::PrepassDrawContext& a_draw) noexcept
		{
			if (!a_draw.InWorldPrepass())
				return {};
			const auto* property = a_draw.LightingProperty();
			auto record = property && property->material ? Tags().Lookup(property->material) : engine::PrepassRecord{};
			if (record.Object().id != 0)
				record.blendedClass = static_cast<std::uint8_t>(TruePBRRecord::ClassTag);
			return record;
		}
	}

	bool RegisterPrepassClassifier(Feature& a_owner)
	{
		return engine::RegisterPrepassRecordClassifier(a_owner, &ClassifyRecord);
	}
}
