#pragma once

#include <DirectXMath.h>

namespace RE
{
	class BSGeometry;
	class BSSkyShaderProperty;
	class NiColor;
	class TESObjectCELL;
}

namespace cs::engine
{
	// The weather sun's normalized propagation direction, away from the sun.
	bool TryGetSunDirectionWS(float& outX, float& outY, float& outZ) noexcept;

	// "Scene" is the cell's own light and ambient inside a clip volume.
	bool TryGetSceneSunDirectionWS(float& outX, float& outY, float& outZ) noexcept;
	// Linear radiance as the deferred sun pass receives it.
	bool TryGetSceneSunLightColor(DirectX::XMFLOAT3& a_color) noexcept;
	// World ambient: channel c is pow(max(0, dot(rows[c], (N, 1))), 2.2).
	bool TryGetSceneAmbientRows(DirectX::XMFLOAT4 (&a_rows)[3]) noexcept;

	// Unit direction from the camera to the drawn sun disc.
	bool TryGetSunDiscDirectionWS(float& outX, float& outY, float& outZ) noexcept;
	[[nodiscard]] float SunDiscVisibility() noexcept;

	// The weather sun's linear radiance for another diffuse color.
	bool TryGetSunLightColor(const RE::NiColor& a_diffuse, DirectX::XMFLOAT3& a_color) noexcept;

	// Composite fog glare: lerp(fog, color, pow(dot(view, sun), 8) * intensity).
	struct SunGlare
	{
		DirectX::XMFLOAT3 color{};
		// The sun disc fade; zero outside Sky::Mode::kFull.
		float intensity = 0.0f;
		// Towards the weather sun, in rooms too.
		DirectX::XMFLOAT3 direction{};
	};
	[[nodiscard]] SunGlare GetSunGlare() noexcept;

	// The geometry's sky shader property; null for any other.
	RE::BSSkyShaderProperty* GetSkyShaderProperty(RE::BSGeometry* a_geometry);
	const RE::BSSkyShaderProperty* GetSkyShaderProperty(const RE::BSGeometry* a_geometry);

	// Redraws a frozen sky. a_parts also rebuilds its parts; only if IsFullSky().
	void RefreshFrozenSky(bool a_parts = false);

	// Sky::Flags::kHideSky: the sky is not rendered this frame.
	bool IsSkyHidden() noexcept;

	// Sky::Mode::kFull: the exterior sky lights the scene.
	bool IsFullSky() noexcept;

	// Interior cell, no-sky worldspace, or Sky::mode != kFull.
	bool IsInterior() noexcept;

	bool IsSkylessInterior() noexcept;

	// Interior cell with both sun-shadow bits: the engine renders sun cascades.
	bool InteriorRendersSunShadows(const RE::TESObjectCELL& a_cell) noexcept;

	// The engine's main sun-shadow eligibility for the current cell.
	bool HasSunShadows() noexcept;
}
