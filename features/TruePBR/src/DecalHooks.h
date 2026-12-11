#pragma once

#include "MaterialRegistry.h"

namespace cs::features::true_pbr
{
	using DecalShadingEnabled = bool (*)() noexcept;

	// a_enabled gates projected decal groups on the render thread.
	[[nodiscard]] bool InstallDecalHooks(DecalShadingEnabled a_enabled);

	// The current projected decal group's record id; 0 for a vanilla group.
	[[nodiscard]] RecordId DecalGroupRecord() noexcept;
}
