#pragma once

namespace cs::features::shader_fixes
{
	// Blends the ground textures of neighboring land quads at their borders.
	void InstallLandscapeSeams();
}
