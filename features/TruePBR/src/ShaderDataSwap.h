#pragma once

#include "MaterialRegistry.h"

namespace RE
{
	class BSShaderData;
}

namespace cs::features::true_pbr
{
	// Needs a texture set; the engine then loads only the PBR textures.
	void ShaderDataSwap(RE::BSShaderData& a_data, const MaterialRecord& a_record);

	// The inverse for the fields ShaderDataSwap writes; the rest keep PbrMaterial's defaults.
	[[nodiscard]] PbrMaterial VanillaValues(const RE::BSShaderData& a_data);
}
