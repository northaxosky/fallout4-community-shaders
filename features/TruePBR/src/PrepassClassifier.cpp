#include "PrepassClassifier.h"

#include "../Shaders/FO4/TruePBR/Record.h"
#include "MaterialTags.h"
#include "RecordTextures.h"
#include "Render/PrepassLane.h"
#include "ShaderDefines.h"

#include "RE/B/BSLightingShaderProperty.h"

#include <algorithm>

namespace cs::features::true_pbr
{
	namespace
	{
		ShadingEnabled g_shadingEnabled = nullptr;

		[[nodiscard]] bool HasLayerRmaos(const engine::PrepassRecord& a_record) noexcept
		{
			return std::ranges::any_of(a_record.layers, [](const auto& a_layer) { return a_layer.Texture(engine::PrepassRecordTexture::kRmaos) != nullptr; });
		}

		engine::PrepassRecord ClassifyRecord(engine::PrepassDrawContext& a_draw) noexcept
		{
			if (!a_draw.HasExtraTargets())
				return {};
			const auto* property = a_draw.LightingProperty();
			auto record = property && property->material ? Tags().Lookup(property->material) : engine::PrepassRecord{};
			if (record.Object().id != 0)
				record.blendedClass = static_cast<std::uint8_t>(TruePBRRecord::BlendedClassTag);
			// Landscape only; the vanilla shader would read the RMAOS as _s.
			if (HasLayerRmaos(record) && !g_shadingEnabled()) {
				for (auto& layer : record.layers)
					layer.textures = {};
			}
			return record;
		}

		std::uint16_t ClassifyLand(const RE::BGSTextureSet& a_set, RE::NiPointer<RE::NiTexture>& a_rmaos)
		{
			const auto* record = FindLandscapeRecord(a_set, a_rmaos);
			return record ? record->id : std::uint16_t{};
		}
	}

	bool RegisterPrepassClassifier(Feature& a_owner, ShadingEnabled a_enabled)
	{
		g_shadingEnabled = a_enabled;
		return engine::RegisterPrepassRecordClassifier(a_owner, { .classify = &ClassifyRecord, .variant = &kPrepassDraw, .classifyLand = &ClassifyLand });
	}
}
