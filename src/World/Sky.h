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
	// Normalized light propagation direction, away from the sun.
	bool TryGetSunDirectionWS(float& outX, float& outY, float& outZ) noexcept;

	// Unit direction from the camera to the drawn sun disc.
	bool TryGetSunDiscDirectionWS(float& outX, float& outY, float& outZ) noexcept;

	// Linear sun radiance as the deferred sun pass receives it.
	bool TryGetSunLightColor(DirectX::XMFLOAT3& a_color) noexcept;
	// The same radiance for another sun diffuse color.
	bool TryGetSunLightColor(const RE::NiColor& a_diffuse, DirectX::XMFLOAT3& a_color) noexcept;

	// Composite fog glare: lerp(fog, color, pow(dot(view, sun), 8) * intensity).
	struct SunGlare
	{
		DirectX::XMFLOAT3 color{};
		// The sun disc fade; zero outside Sky::Mode::kFull.
		float intensity = 0.0f;
	};
	[[nodiscard]] SunGlare GetSunGlare() noexcept;

	// The geometry's sky shader property; null for any other.
	RE::BSSkyShaderProperty* GetSkyShaderProperty(RE::BSGeometry* a_geometry);
	const RE::BSSkyShaderProperty* GetSkyShaderProperty(const RE::BSGeometry* a_geometry);

	// Redraws the sky after an edit; menus and frozen time stop its own update.
	// a_parts also rebuilds clouds, precipitation and effects, frozen or not. Only
	// IsFullSky() handles that; an interior would keep the request.
	void RefreshFrozenSky(bool a_parts = false);

	// Sky::Flags::kHideSky: the sky is not rendered this frame.
	bool IsSkyHidden() noexcept;

	// Sky::Mode::kFull: the exterior sky lights the scene.
	bool IsFullSky() noexcept;

	// Interior cell, no-sky worldspace, or Sky::mode != kFull.
	bool IsInterior() noexcept;

	// Interior cell with both sun-shadow bits: the engine renders sun cascades.
	bool InteriorRendersSunShadows(const RE::TESObjectCELL& a_cell) noexcept;

	// The engine's main sun-shadow eligibility for the current cell.
	bool HasSunShadows() noexcept;
}
