#pragma once

#include "../../package/Shaders/FO4/PrepassLane.h"
#include "../../package/Shaders/FO4/PrepassRecordId.h"
#include "Render/ObjectLOD.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

struct ID3D11ShaderResourceView;

namespace RE
{
	class Actor;
	class BGSTextureSet;
	class BSLightingShaderProperty;
	class BSRenderPass;
	class TESObjectREFR;
	class TESRace;
	class NiTexture;
	template <class>
	class NiPointer;
}

namespace cs
{
	class Feature;
}

namespace cs::telemetry
{
	class Sink;
}

namespace cs::engine
{
	struct ScopedShaderDefine;

	enum class PrepassBakePath
	{
		kCommandBuffer,  // once, when the pass is created
		kImmediate       // every frame, from BSDFPrePassShader::SetupGeometry
	};

	enum class PrepassDrawFlag : std::uint32_t
	{
		kObjectLOD = PrepassLaneFlag::ObjectLOD,
		kTerrainVariation = PrepassLaneFlag::TerrainVariation,
		kExtendedMaterials = PrepassLaneFlag::ExtendedMaterials,
		kHumanSkin = PrepassLaneFlag::HumanSkin,
		kFaceOnlySkin = PrepassLaneFlag::FaceOnlySkin,
		kGroundContact = PrepassLaneFlag::GroundContact
	};

	struct PrepassLanePayload
	{
		std::uint32_t flags = 0;
		std::uint32_t recordId = 0;
		// Float bits: grass canopy height, or a record's live emissive multiplier.
		std::uint32_t scalarBits = 0;
		// PrepassLaneTexture bits of the record textures bound for this draw.
		std::uint16_t texturesBound = 0;
		std::uint16_t actorSlot = 0;
	};
	static_assert(sizeof(PrepassLanePayload) == 16);
	static_assert((offsetof(PrepassLanePayload, actorSlot) - offsetof(PrepassLanePayload, texturesBound)) * 8 == PrepassLaneActor::SlotShift);

	// Computes each shared draw fact at most once.
	class PrepassDrawContext
	{
	public:
		PrepassDrawContext(RE::BSRenderPass* a_pass, PrepassBakePath a_path) noexcept :
			pass(a_pass), path(a_path) {}

		[[nodiscard]] bool InObjectLOD() noexcept
		{
			if (!_inObjectLOD)
				_inObjectLOD = IsObjectLODShape(pass);
			return *_inObjectLOD;
		}

		[[nodiscard]] RE::BSLightingShaderProperty* LightingProperty() noexcept;

		// The placed object that owns the geometry, or null.
		[[nodiscard]] RE::TESObjectREFR* Reference() noexcept;

		// The actor that owns the geometry, or null.
		[[nodiscard]] const RE::Actor* Actor() noexcept;

		// The race of the actor that owns the geometry, or null.
		[[nodiscard]] const RE::TESRace* Race() noexcept;

		// World and Interface3D prepasses replay the baked draws.
		[[nodiscard]] bool HasExtraTargets() const noexcept;

		RE::BSRenderPass* pass;
		PrepassBakePath path;

	private:
		std::optional<bool> _inObjectLOD;
		std::optional<RE::BSLightingShaderProperty*> _lightingProperty;
		std::optional<RE::TESObjectREFR*> _reference;
	};

	enum class PrepassRecordTexture : std::size_t
	{
		kDisplacement,
		kFeatures0,
		kFeatures1,
		// Skinned decals only: their material class has no glow map.
		kEmissive,
		// Landscape only: replaces the engine's _s at t8 + layer.
		kRmaos,
		kCount
	};

	inline constexpr std::size_t kPrepassRecordLayers = PrepassLandscapeLane::LayerCount;

	struct PrepassRecordLayer
	{
		std::uint16_t id = 0;  // 0 is none
		std::array<RE::NiTexture*, static_cast<std::size_t>(PrepassRecordTexture::kCount)> textures{};

		[[nodiscard]] RE::NiTexture* Texture(PrepassRecordTexture a_texture) const noexcept { return textures[static_cast<std::size_t>(a_texture)]; }
	};

	// Objects use layer 0, landscape quads all four.
	struct PrepassRecord
	{
		std::array<PrepassRecordLayer, kPrepassRecordLayers> layers{};
		// MRT3 class a blended draw writes while the owner is enabled; 0 is none.
		std::uint8_t blendedClass = 0;
		// The record can change later, so the draw stays out of command buffers.
		bool neverBake = false;

		[[nodiscard]] const PrepassRecordLayer& Object() const noexcept { return layers[0]; }
	};

	using PrepassDrawClassifier = bool (*)(PrepassDrawContext& a_draw) noexcept;
	using PrepassRecordClassifier = PrepassRecord (*)(PrepassDrawContext& a_draw) noexcept;
	// Returns the mesh's canopy height for the pixel shader.
	using PrepassGrassClassifier = float (*)(PrepassDrawContext& a_draw) noexcept;
	// Returns the owning actor's slot, 0 for none; a baked slot must never move.
	using PrepassActorClassifier = std::uint16_t (*)(PrepassDrawContext& a_draw) noexcept;

	// The record ID of a land texture set, 0 for none, and its RMAOS texture.
	using PrepassLandClassifier = std::uint16_t (*)(const RE::BGSTextureSet& a_set, RE::NiPointer<RE::NiTexture>& a_rmaos);

	struct PrepassLaneStats
	{
		std::uint64_t baked = 0;          // draws whose lane was written
		std::uint64_t unavailable = 0;    // the variant has no lane constant
		std::uint64_t textured = 0;       // immediate draws that bound a record texture
		std::uint64_t keptImmediate = 0;  // bakes skipped for record draws
		std::uint64_t blendedClaims = 0;  // immediate draws that claimed a blended class
	};

	struct PrepassClassifierStats
	{
		std::uint64_t classified = 0;
		std::uint64_t flagged = 0;
	};

	// Baked records ignore enablement; immediate draws skip disabled owners.
	[[nodiscard]] bool RegisterPrepassDrawClassifier(Feature& a_owner, PrepassDrawFlag a_flag, PrepassDrawClassifier a_classifier);
	struct PrepassRecordOwner
	{
		PrepassRecordClassifier classify = nullptr;
		// The define a record draw binds while the owner is enabled; null for none.
		const ScopedShaderDefine* variant = nullptr;
		// Only an owner with land records gets landscape draws.
		PrepassLandClassifier classifyLand = nullptr;
	};

	// Always run in load order; the first owner with a record takes the draw.
	[[nodiscard]] bool RegisterPrepassRecordClassifier(Feature& a_owner, const PrepassRecordOwner& a_records);
	// 0 without a record owner.
	[[nodiscard]] std::uint16_t ClassifyPrepassLand(const RE::BGSTextureSet& a_set, RE::NiPointer<RE::NiTexture>& a_rmaos);
	// Render thread only: grass never bakes. Skipped while the owner is disabled.
	[[nodiscard]] bool RegisterPrepassGrassClassifier(Feature& a_owner, PrepassGrassClassifier a_classifier);
	// Any thread. Baked slots ignore enablement; immediate ones do not.
	[[nodiscard]] bool RegisterPrepassActorClassifier(Feature& a_owner, PrepassActorClassifier a_classifier);
	// What the current immediate draw bound; empty for a baked or vanilla draw.
	struct PrepassDrawRecord
	{
		std::uint32_t id = 0;
		ID3D11ShaderResourceView* displacement = nullptr;
	};
	[[nodiscard]] PrepassDrawRecord GetPrepassDrawRecord() noexcept;
	[[nodiscard]] PrepassLaneStats GetPrepassLaneStats() noexcept;
	[[nodiscard]] PrepassClassifierStats GetPrepassClassifierStats(PrepassDrawFlag a_flag, PrepassBakePath a_path) noexcept;

	void WritePrepassLaneTelemetry(telemetry::Sink& a_sink, PrepassDrawFlag a_flag, std::string_view a_flagged);
}
