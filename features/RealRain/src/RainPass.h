#pragma once

#include <d3d11.h>

namespace RE
{
	class BSGeometry;
	class BSParticleShaderCubeEmitter;
}

namespace cs
{
	class Feature;
}

// Finds the engine's last rain draw of a frame.
namespace cs::features::rain_pass
{
	using AfterRain = void (*)(ID3D11DeviceContext*, const RE::BSParticleShaderCubeEmitter&);

	// Null unless the geometry draws rain.
	[[nodiscard]] const RE::BSParticleShaderCubeEmitter* GetRainEmitter(const RE::BSGeometry* a_geometry);

	// Startup only. a_afterRain runs after the world's last rain draw of a frame.
	void Install(Feature& a_owner, AfterRain a_afterRain);
	// Render thread, before the frame's first world draw.
	void BeginFrame() noexcept;
}
