#pragma once

#include "MaterialRegistry.h"

namespace cs
{
	class Feature;
}

namespace cs::features::true_pbr
{
	// Load only; landscape layers carry textures only while a_enabled holds.
	[[nodiscard]] bool RegisterPrepassClassifier(Feature& a_owner, ShadingEnabled a_enabled);
}
