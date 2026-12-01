#pragma once

#include <array>
#include <tuple>

namespace cs::engine
{
	// Orthographic view volume in the axis convention of NiFrustumPlanes::Set.
	struct OrthoFrustum
	{
		using Vec = std::array<float, 3>;

		Vec depthAxis{};
		Vec upAxis{};
		Vec rightAxis{};
		Vec origin{};
		float left = 0.0f;
		float right = 0.0f;
		float top = 0.0f;
		float bottom = 0.0f;
		float nearPlane = 0.0f;
		float farPlane = 0.0f;
	};

	// True only when the sphere lies wholly outside one of the six planes.
	[[nodiscard]] constexpr bool SphereOutside(
		const OrthoFrustum& a_frustum,
		const OrthoFrustum::Vec& a_center,
		float a_radius) noexcept
	{
		const auto project = [&](const OrthoFrustum::Vec& a_axis) {
			return a_axis[0] * (a_center[0] - a_frustum.origin[0]) +
			       a_axis[1] * (a_center[1] - a_frustum.origin[1]) +
			       a_axis[2] * (a_center[2] - a_frustum.origin[2]);
		};
		const float depth = project(a_frustum.depthAxis);
		const float right = project(a_frustum.rightAxis);
		const float up = project(a_frustum.upAxis);
		return depth + a_radius < a_frustum.nearPlane || depth - a_radius > a_frustum.farPlane ||
		       right + a_radius < a_frustum.left || right - a_radius > a_frustum.right ||
		       up + a_radius < a_frustum.bottom || up - a_radius > a_frustum.top;
	}

	// Keeps container and leaf tests looser than the culler's own plane test.
	inline constexpr float kRadiusScale = 1.01f;
	inline constexpr float kRadiusPad = 1.0f;

	[[nodiscard]] constexpr bool SphereOutsideLoose(
		const OrthoFrustum& a_frustum,
		const OrthoFrustum::Vec& a_center,
		float a_radius) noexcept
	{
		return SphereOutside(a_frustum, a_center, a_radius * kRadiusScale + kRadiusPad);
	}

	[[nodiscard]] inline bool BoundOutside(const OrthoFrustum& a_frustum, const RE::NiBound& a_bound) noexcept
	{
		return a_bound.fRadius > 0.0f &&
		       SphereOutsideLoose(a_frustum, { a_bound.center.x, a_bound.center.y, a_bound.center.z }, a_bound.fRadius);
	}

	[[nodiscard]] inline OrthoFrustum MakeFrustum(const RE::NiCamera& a_camera) noexcept
	{
		const auto axis = [&](std::size_t a_row) {
			const auto& row = a_camera.world.rotate[a_row];
			return OrthoFrustum::Vec{ row.x, row.y, row.z };
		};
		const auto& translate = a_camera.world.translate;
		// Windows headers define near and far as macros, so bind by position.
		const auto& [left, right, top, bottom, nearZ, farZ, ortho] = a_camera.viewFrustum;
		std::ignore = ortho;
		// NiFrustumPlanes::Set reads rows 0, 1 and 2 as depth, up and right.
		return {
			.depthAxis = axis(0),
			.upAxis = axis(1),
			.rightAxis = axis(2),
			.origin = { translate.x, translate.y, translate.z },
			.left = left,
			.right = right,
			.top = top,
			.bottom = bottom,
			.nearPlane = nearZ,
			.farPlane = farZ
		};
	}
}
