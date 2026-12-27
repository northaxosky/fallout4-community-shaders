#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

struct ID3D11ShaderResourceView;
struct ID3D11Texture2D;

namespace cs
{
	class Feature;
}

namespace cs::engine
{
	// The host renders the sky into the engine reflection cube for consumers.

	// Call during Load or OnPostPostLoad; false keeps the consumer's fallback.
	// a_wantsLod (optional) asks for LOD on the side and down faces.
	// a_skyOnly keeps LOD out for every consumer while this one wants the cube.
	[[nodiscard]] bool RegisterSkyReflectionCubeConsumer(
		std::string_view a_name,
		std::function<bool()> a_wantsCube,
		bool a_skyOnly = false);
	[[nodiscard]] bool RegisterSkyReflectionCubeConsumer(
		Feature& a_owner,
		std::string_view a_name,
		std::function<bool()> a_wantsCube,
		std::function<bool()> a_wantsLod = {});

	// One side face per world frame; the polar faces alternate within it.
	inline constexpr std::uint32_t kSkyReflectionCubeFramesPerCube = 4;

	// Render thread. Null unless all six faces are fresh; at most 256² a face.
	[[nodiscard]] ID3D11ShaderResourceView* GetSkyReflectionCubeSRV() noexcept;

	// Render thread. The engine cube render target, at the configured size.
	[[nodiscard]] ID3D11Texture2D* GetSkyReflectionCubeTexture() noexcept;

	struct SkyReflectionCubeCapture
	{
		std::uint32_t face = 0;
		// Unique per face render, so a draw hook can act once per face.
		std::uint64_t serial = 0;
	};

	// Render thread. Set only while the host clicks a face of the engine cube.
	[[nodiscard]] std::optional<SkyReflectionCubeCapture> GetSkyReflectionCubeCapture() noexcept;

	// Render thread. Reapplies the face cull; LOD passes leave a stale one.
	void ReselectSkyReflectionCubeCull() noexcept;

	// Engine cube and depth face size; set before the renderer creates targets.
	void SetSkyReflectionCubeSize(std::uint32_t a_size) noexcept;

	struct SkyReflectionCubeStatus
	{
		bool hookInstalled = false;
		bool disabled = false;
		bool valid = false;
		std::uint32_t faceMask = 0;
		std::uint32_t consumers = 0;
		std::uint64_t renders = 0;
		std::uint64_t faces = 0;
		std::uint64_t lodFaces = 0;
		std::uint64_t invalidations = 0;
		std::uint64_t unboundTargets = 0;
		std::uint64_t skippedNoDemand = 0;
		std::uint64_t skippedInterior = 0;
		std::uint64_t skippedSkyHidden = 0;
		std::uint64_t skippedNoCamera = 0;
		std::uint64_t skippedNoTargets = 0;
		std::uint64_t skippedNoWorld = 0;
	};

	[[nodiscard]] SkyReflectionCubeStatus GetSkyReflectionCubeStatus() noexcept;
}
