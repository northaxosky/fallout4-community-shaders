#pragma once

#include "Render/Occlusion/PrecipitationOcclusion.h"

namespace cs::engine
{
	// Seeds the capture's culling group with leaves, not whole cells.
	[[nodiscard]] HookInstall InstallOccluderGatherHook();
}
