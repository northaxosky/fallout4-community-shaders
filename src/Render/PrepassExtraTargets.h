#pragma once

#include <cstdint>
#include <functional>

struct ID3D11ShaderResourceView;

namespace cs::telemetry
{
	class Sink;
}

namespace cs
{
	class Feature;
}

namespace cs::engine
{
	enum class PrepassExtraWritePhase : std::uint8_t
	{
		kNative,
		kTerrainColor,
		kTerrainData,
		// Projected decals: material channels and a claimed class only.
		kDecal
	};

	enum class PrepassAuxChannel : std::uint8_t
	{
		kParallaxShadow,   // R, neutral 1
		kHumanSkin,        // G, neutral 0
		kGroundContact,    // G from 1/4 to 3/4 and A, or A's low bit under PBR lobes
		kMaterialAO,       // B on skin and PBR materials, neutral 1
		kGrassClump,       // A of vanilla grass, neutral 0; PBR lobes own theirs
		kTerrainLodDepth,  // G codes 1-32 and B on opaque distant land
		kCount
	};

	// True while a world or Interface3D prepass renders into the extra targets.
	[[nodiscard]] bool PrepassTargetsOpen() noexcept;

	class ScopedPrepassExtraWritePhase
	{
	public:
		explicit ScopedPrepassExtraWritePhase(PrepassExtraWritePhase a_phase) noexcept;
		~ScopedPrepassExtraWritePhase() noexcept;
		ScopedPrepassExtraWritePhase(const ScopedPrepassExtraWritePhase&) = delete;
		ScopedPrepassExtraWritePhase& operator=(const ScopedPrepassExtraWritePhase&) = delete;

	private:
		PrepassExtraWritePhase _previous;
	};

	// Render thread, per draw or decal group, whose end clears it. 0 is none.
	void SetPrepassBlendedClass(std::uint8_t a_class) noexcept;

	void WritePrepassExtraTargetTelemetry(telemetry::Sink& a_sink);

	// Load/OnPostPostLoad only; a channel is active while any owner's claim is.
	[[nodiscard]] bool RegisterPrepassAuxChannel(Feature& a_owner, PrepassAuxChannel a_channel, std::function<bool()> a_active);
	// Null unless written this frame.
	[[nodiscard]] ID3D11ShaderResourceView* GetPrepassAuxSRV(PrepassAuxChannel a_channel) noexcept;
	// The same for the record target: F0 or masks in RGB, the record id in alpha.
	[[nodiscard]] bool RegisterPrepassRecordTarget(Feature& a_owner, std::function<bool()> a_active, bool a_tagsClass = false);
	[[nodiscard]] ID3D11ShaderResourceView* GetPrepassRecordSRV() noexcept;
	// Load/OnPostPostLoad only; MRT4 alpha carries 1 - vertexAO, kept under hair.
	[[nodiscard]] bool RegisterPrepassVertexAO();
	// Load/OnPostPostLoad only; MRT2 alpha carries the water film of opaque hair.
	[[nodiscard]] bool RegisterPrepassHairFilm();
}
