#pragma once

#include "MaterialRegistry.h"

namespace cs::features::true_pbr
{
	// The current projected decal group; no record for a vanilla group.
	struct DecalGroup
	{
		RecordId record = 0;
		bool emissive = false;

		bool operator==(const DecalGroup&) const = default;
	};

	// a_enabled gates projected decal groups on the render thread.
	[[nodiscard]] bool InstallDecalHooks(ShadingEnabled a_enabled);

	[[nodiscard]] DecalGroup CurrentDecalGroup() noexcept;
}
