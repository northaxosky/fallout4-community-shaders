#pragma once

#include "Render/ShaderInjectionTargets.h"

#include <cstdint>

namespace RE
{
	class BSRenderPass;
	class BSShader;
}

namespace cs::engine
{
	// Per pass: SetupGeometry, draw flush, RestoreGeometry; null skips one.
	struct GeometryObserver
	{
		void (*setup)(RE::BSShader*, RE::BSRenderPass*) noexcept;    // before SetupGeometry
		void (*restore)(RE::BSShader*, RE::BSRenderPass*) noexcept;  // after RestoreGeometry
	};

	// Startup only; the first observer of a target hooks its vtable pair once.
	void ObserveShaderGeometry(ShaderInjectionTarget a_target, GeometryObserver a_observer);
}
