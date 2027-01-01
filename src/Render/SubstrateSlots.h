#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cs::render
{
	enum class SlotKind : std::uint8_t
	{
		kConstantBuffer,
		kTexture,
		kSampler,
		// Output slot; no reflected name, so it is never validated.
		kRenderTarget
	};

	enum SlotStage : std::uint8_t
	{
		kSlotVertex = 1 << 0,
		kSlotPixel = 1 << 1,
		kSlotCompute = 1 << 2,
		kSlotAnyStage = kSlotVertex | kSlotPixel | kSlotCompute
	};

	// Consecutive slots of one owner; exclusive runs reject unlisted names.
	struct SlotBlock
	{
		static constexpr std::size_t kMaxCount = 10;

		SlotKind kind;
		std::uint8_t stages;
		bool exclusive;
		std::uint32_t first;
		std::uint32_t count;
		std::array<std::string_view, kMaxCount> names;

		template <std::size_t N>
		constexpr SlotBlock(SlotKind a_kind, std::uint8_t a_stages, bool a_exclusive, std::uint32_t a_first,
			const std::string_view (&a_names)[N]) noexcept :
			kind(a_kind),
			stages(a_stages),
			exclusive(a_exclusive),
			first(a_first),
			count(static_cast<std::uint32_t>(N)),
			names{}
		{
			static_assert(N <= kMaxCount);
			for (std::size_t i = 0; i < N; ++i)
				names[i] = a_names[i];
		}

		constexpr SlotBlock(SlotKind a_kind, std::uint8_t a_stages, std::uint32_t a_first, std::uint32_t a_count = 1) noexcept :
			kind(a_kind),
			stages(a_stages),
			exclusive(false),
			first(a_first),
			count(a_count),
			names{}
		{}

		constexpr operator std::uint32_t() const noexcept { return first; }
		constexpr std::uint32_t last() const noexcept { return first + count - 1; }
	};

	// Host-owned, every stage.
	inline constexpr std::uint32_t kFrameDataSlot = 4;
	inline constexpr std::uint32_t kSharedDataSlot = 5;
	inline constexpr std::uint32_t kFeatureDataSlot = 6;
	inline constexpr std::uint32_t kFO4SharedDataSlot = 7;
	inline constexpr std::uint32_t kSubstrateBufferCount = 4;
	inline constexpr SlotBlock kSubstrateBuffers{ SlotKind::kConstantBuffer, kSlotAnyStage, true, kFrameDataSlot,
		{ "PerFrame", "SharedData", "FeatureData", "FO4SharedData" } };
	inline constexpr SlotBlock kCanonicalDepthSlot{ SlotKind::kTexture, kSlotAnyStage, true, 17, { "DepthTexture" } };
	inline constexpr SlotBlock kFullscreenDebugTextureSlot{ SlotKind::kTexture, kSlotAnyStage, true, 61, { "DebugTexture" } };

	// Vertex and pixel, host-owned.
	// Per-draw; TerrainBlending reuses b8 in a disjoint PS.
	inline constexpr SlotBlock kForwardDrawSlot{ SlotKind::kConstantBuffer, kSlotVertex | kSlotPixel, false, 8, { "PerShader" } };

	// Vertex, by owner.
	inline constexpr SlotBlock kGrassCollisionFieldSlot{ SlotKind::kTexture, kSlotVertex, true, 100, { "Collision" } };
	// Stock Effect VS binds IndexedTextureData at b11.
	inline constexpr SlotBlock kGrassCollisionConstantsSlot{ SlotKind::kConstantBuffer, kSlotVertex, false, 11, { "GrassCollisionPerFrame" } };
	inline constexpr SlotBlock kGrassWindSlot{ SlotKind::kConstantBuffer, kSlotVertex, true, 3, { "GrassWindParams" } };

	// Pixel, host-owned.
	// Engine owns s0-s15; ShaderInjection binds this per draw, never per frame.
	inline constexpr SlotBlock kLensSamplerSlot{ SlotKind::kSampler, kSlotPixel, false, 11, { "PostLensSampler" } };
	inline constexpr SlotBlock kBloomSamplerSlot{ SlotKind::kSampler, kSlotPixel, false, 12, { "PostBloomSampler" } };
	inline constexpr SlotBlock kLinearClampSamplerSlot{ SlotKind::kSampler, kSlotPixel, false, 13, { "LinearSampler" } };
	// Stock Sky reads the world depth at the canonical slot under its own name.
	inline constexpr SlotBlock kSkyDepthSlot{ SlotKind::kTexture, kSlotPixel, true, 17, { "TexDepthSampler" } };

	// Pixel, by owner.
	inline constexpr SlotBlock kDropSceneSlot{ SlotKind::kTexture, kSlotPixel, true, 54, { "DropScene" } };
	inline constexpr SlotBlock kEffectOutputSlot{ SlotKind::kTexture, kSlotPixel, true, 89, { "EffectOutput" } };
	inline constexpr SlotBlock kGradingLutSlot{ SlotKind::kTexture, kSlotPixel, true, 62, { "GradingLUT" } };
	inline constexpr SlotBlock kExternalLutSlot{ SlotKind::kTexture, kSlotPixel, true, 96, { "PostLut2D", "PostLut3D" } };
	inline constexpr SlotBlock kDisplayLutSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 120, { "TexDisplayLut0", "TexDisplayLut1", "TexDisplayLut2", "TexDisplayLut3" } };
	inline constexpr SlotBlock kFinishingLutSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 124, { "TexFinishingLut0", "TexFinishingLut1", "TexFinishingLut2", "TexFinishingLut3" } };
	inline constexpr SlotBlock kGradeCurveSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 1, { "ColorCB" } };
	inline constexpr SlotBlock kPostGradeSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 11, { "PostGradeData" } };
	inline constexpr SlotBlock kPostInputsSlot{ SlotKind::kTexture, kSlotPixel, true, 63, { "PostBloom", "PostAdaptation" } };
	inline constexpr SlotBlock kGhostSlot{ SlotKind::kTexture, kSlotPixel, true, 90, { "TexPhysicalFlare", "TexWaveTiles" } };
	inline constexpr SlotBlock kDiffractionSlot{ SlotKind::kTexture, kSlotPixel, true, 92, { "TexWaveKernel", "TexWaveRegions", "TexWaveSources", "TexWaveTail" } };
	inline constexpr SlotBlock kDiffractionConstantsSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 13, { "DiffractionParameters" } };
	inline constexpr SlotBlock kPostSceneSlot{ SlotKind::kTexture, kSlotPixel, true, 116, { "PostScene", "PostFlare", "PostLens", "PostGlare" } };
	inline constexpr SlotBlock kOpticsSlot{ SlotKind::kTexture, kSlotPixel, true, 114, { "PostCamera", "PostDepth" } };
	inline constexpr SlotBlock kOpticsConstantsSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 12, { "PostOptics" } };
	inline constexpr SlotBlock kPostCompositeSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 3, { "PostCompositeData" } };
	inline constexpr SlotBlock kLocalExposureSlot{ SlotKind::kTexture, kSlotPixel, true, 99, { "TexLocalExposureLog", "TexLuminanceGrid", "TexBlurredLuminance" } };
	inline constexpr SlotBlock kLocalExposureConstantsSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 8, { "LocalExposureCB" } };
	inline constexpr SlotBlock kCloudShadowsSlot{ SlotKind::kTexture, kSlotPixel, true, 25, { "CloudShadowsTexture" } };
	inline constexpr SlotBlock kCloudLayerCubeSlot{ SlotKind::kTexture, kSlotPixel, false, 26, { "CloudLayerTexture" } };
	inline constexpr SlotBlock kHairTangentShiftSlot{ SlotKind::kTexture, kSlotPixel, true, 73, { "TexTangentShift" } };
	inline constexpr SlotBlock kSkinDetailNormalSlot{ SlotKind::kTexture, kSlotPixel, true, 74, { "TexSkinDetailNormal" } };
	inline constexpr SlotBlock kSkinDetailSamplerSlot{ SlotKind::kSampler, kSlotPixel, false, 15, { "DetailSampler" } };
	// Rows of the actor slots in the prepass lane.
	inline constexpr SlotBlock kSkinActorWetnessSlot{ SlotKind::kTexture, kSlotPixel, true, 75, { "ActorWetness" } };
	inline constexpr SlotBlock kCloudOverlayConstantsSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 8, { "Overlay" } };
	// Reflections, environment, then the cube water and SSLR name themselves.
	inline constexpr SlotBlock kDynamicCubemapsSlot{ SlotKind::kTexture, kSlotPixel, true, 30,
		{ "EnvReflectionsTexture", "EnvTexture", "" } };
	// The box-mipped sharp twin of the reflections cube.
	inline constexpr SlotBlock kDynamicCubemapsCompositionSlot{ SlotKind::kTexture, kSlotPixel, true, 41, { "SharpReflectionsTexture" } };
	// Rebound per prepass draw to the one slice its height texture owns.
	inline constexpr SlotBlock kHeightPyramidSlot{ SlotKind::kTexture, kSlotPixel, true, 24, { "TexHeightPyramids" } };
	inline constexpr SlotBlock kLlfStrictSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 3, { "StrictLightData" } };
	inline constexpr SlotBlock kLlfRasterSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 11, { "LightLimitFixDraw" } };
	inline constexpr SlotBlock kLlfForwardSlot{ SlotKind::kTexture, kSlotPixel, true, 34,
		{ "Cones", "lights", "lightList", "lightGrid" } };
	inline constexpr SlotBlock kLlfLocalShadowSlot{ SlotKind::kTexture, kSlotPixel, true, 102,
		{ "LocalShadows", "LocalShadowMaps" } };
	// FO4: native composite inputs hold the low slots; keep main's t26-t29.
	inline constexpr SlotBlock kSsgiCompositionSlot{ SlotKind::kTexture, kSlotPixel, true, 26,
		{ "OcclusionTexture", "BounceLumaTexture", "BounceChromaTexture", "NormalTexture" } };
	// FO4: upstream's t80 is a landscape displacement layer.
	inline constexpr SlotBlock kRaindropSlot{ SlotKind::kTexture, kSlotPixel, true, 86, { "TexRaindropNormals", "TexRainSky" } };
	inline constexpr SlotBlock kSsgiSpecularSlot{ SlotKind::kTexture, kSlotPixel, true, 38, { "SpecularTexture" } };
	inline constexpr SlotBlock kSssConsumerSlot{ SlotKind::kConstantBuffer, kSlotPixel, true, 9, { "Consumer" } };
	inline constexpr SlotBlock kTerrainBlendingObjectDepthSlot{ SlotKind::kTexture, kSlotPixel, true, 55,
		{ "TerrainBlendingMaskTexture" } };
	inline constexpr SlotBlock kTerrainBlendingLandSlot{ SlotKind::kTexture, kSlotPixel, true, 56, { "LandVertices", "ContactSurface" } };
	inline constexpr SlotBlock kTerrainBlendingReplaySlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 8,
		{ "TerrainBlendingDraw" } };
	// A texture: every vertex buffer slot keeps another owner's data, never zero.
	inline constexpr SlotBlock kTerrainBlendingReplayVertexSlot{ SlotKind::kTexture, kSlotVertex, true, 101,
		{ "TerrainBlendingMask" } };
	// Per landscape draw, one slot per layer.
	inline constexpr SlotBlock kLandscapeDisplacementSlot{ SlotKind::kTexture, kSlotPixel, true, 78,
		{ "g_tLandDisplacement[0]", "g_tLandDisplacement[1]", "g_tLandDisplacement[2]", "g_tLandDisplacement[3]" } };
	// Per landscape draw: the blend, then color, normal, _s, RMAOS per layer.
	inline constexpr SlotBlock kLandscapeSeamsSlot{ SlotKind::kTexture, kSlotPixel, true, 104,
		{ "Weights", "Quad", "Extras[0]", "Extras[1]", "Extras[2]", "Extras[3]", "Extras[4]", "Extras[5]", "Extras[6]", "Extras[7]" } };
	// Per decal group; disjoint from the prepass's b8 replay buffer.
	inline constexpr SlotBlock kTruePBRDecalDrawSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 8,
		{ "TruePBRDecalDraw" } };
	// Per forward lighting draw; disjoint from LLF's raster and grass's vertex b11.
	inline constexpr SlotBlock kTruePBRForwardDrawSlot{ SlotKind::kConstantBuffer, kSlotPixel, false, 11,
		{ "TruePBRForwardDraw" } };
	// The record textures in PrepassRecordTexture order.
	inline constexpr SlotBlock kTruePBRForwardTexturesSlot{ SlotKind::kTexture, kSlotPixel, true, 82,
		{ "g_tPbrDisplacement", "g_tPbrFeatures0", "g_tPbrFeatures1", "g_tPbrEmissive" } };
	// Stock DFComposite's probe cube.
	inline constexpr SlotBlock kVanillaPbrAuthoredCubeSlot{ SlotKind::kTexture, kSlotPixel, false, 8, { "g_tIblProbeCube" } };
	inline constexpr SlotBlock kVolumetricShadowsMapSlot{ SlotKind::kTexture, kSlotPixel, true, 18, { "SharedShadowMap" } };
	inline constexpr SlotBlock kVolumetricShadowsLightsSlot{ SlotKind::kTexture, kSlotPixel, true, 98,
		{ "DirectionalShadowLights" } };
	inline constexpr SlotBlock kWaterCausticsSlot{ SlotKind::kTexture, kSlotPixel, true, 65, { "WaterCaustics" } };
	inline constexpr SlotBlock kWaterCausticsSamplerSlot{ SlotKind::kSampler, kSlotPixel, false, 14, { "SampColorSampler" } };

	// Pixel and compute, host-owned.
	// Aux: R parallax shadow, G skin or contact, B AO, A clump, lean or PBR.
	inline constexpr SlotBlock kPrepassAuxSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 66, { "Aux" } };
	// The record target: a PBR pixel's F0 or skin masks, and the record id.
	inline constexpr SlotBlock kPrepassRecordSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 67, { "F0" } };
	// MRT0, MRT1, MRT3 (gloss, class), MRT4; contiguous for one bind.
	inline constexpr SlotBlock kGBufferViewSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 69,
		{ "Albedo", "Normal", "Material", "Emissive" } };
	// The prepass MRT2, for the light and reflection passes.
	inline constexpr SlotBlock kGBufferEnvironmentSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 43,
		{ "Environment" } };

	// Pixel and compute, by owner.
	inline constexpr SlotBlock kIblSHSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 76,
		{ "EnvIBLTexture", "SkyIBLTexture" } };
	inline constexpr SlotBlock kSsgiConsumerSlot{ SlotKind::kConstantBuffer, kSlotPixel | kSlotCompute, true, 10, { "Consumer" } };
	// The sun mask, then the half-resolution result for local lights.
	inline constexpr SlotBlock kScreenSpaceShadowsSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 45,
		{ "ScreenSpaceShadowsTexture", "LocalContactShadowTexture" } };
	inline constexpr SlotBlock kSkylightingProbeSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 50,
		{ "SkylightingProbeArray" } };
	inline constexpr SlotBlock kSkylightingCoverageSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 51,
		{ "SkylightingProbeCoverage", "SkylightingZenithDepth" } };
	inline constexpr SlotBlock kSkylightingShadowVisibilitySlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 53,
		{ "ShadowVisibilityProbeArray" } };
	inline constexpr SlotBlock kTerrainShadowsHeightSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 60,
		{ "ShadowHeightTexture" } };
	inline constexpr SlotBlock kTruePBRRecordTableSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 68, { "Records" } };
	inline constexpr SlotBlock kSkinMaterialsSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 88, { "Materials" } };
	inline constexpr SlotBlock kTruePBRGlintNoiseSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 20, { "Glint2023NoiseMap" } };
	inline constexpr SlotBlock kVanillaPbrEnvmapTableSlot{ SlotKind::kTexture, kSlotPixel | kSlotCompute, true, 42, { "EnvmapTableTexture" } };

	// Compute, by owner.
	// Far gather borrows CS t17 for a CoC mip. The compute pass saves and restores the borrowed slot.
	inline constexpr SlotBlock kDofGatherSlot{ SlotKind::kTexture, kSlotCompute, true, 17, { "TexGatherCoC3" } };
	inline constexpr SlotBlock kLlfTiledSlot{ SlotKind::kTexture, kSlotCompute, false, 8, { "LightLimitFixLights" } };
	inline constexpr SlotBlock kSssConstantsSlot{ SlotKind::kConstantBuffer, kSlotCompute, 1 };
	inline constexpr SlotBlock kSssLayersSlot{ SlotKind::kConstantBuffer, kSlotCompute, 0 };

	// Render targets, by owner.
	inline constexpr SlotBlock kCloudCaptureTargetSlot{ SlotKind::kRenderTarget, kSlotPixel, 2, 2 };
	// FO4: extra prepass targets follow the engine's six G-buffer targets.
	inline constexpr SlotBlock kPrepassAuxTargetSlot{ SlotKind::kRenderTarget, kSlotPixel, 6 };
	inline constexpr SlotBlock kPrepassRecordTargetSlot{ SlotKind::kRenderTarget, kSlotPixel, 7 };

	// Every named run; ValidateSubstrateSlots checks reflected names against it.
	inline constexpr std::array kSlotTable{
		&kSubstrateBuffers, &kCanonicalDepthSlot, &kFullscreenDebugTextureSlot, &kForwardDrawSlot,
		&kLinearClampSamplerSlot, &kSkyDepthSlot, &kCloudShadowsSlot, &kCloudLayerCubeSlot,
		&kCloudOverlayConstantsSlot, &kHairTangentShiftSlot, &kSkinDetailNormalSlot, &kSkinDetailSamplerSlot, &kSkinActorWetnessSlot, &kSkinMaterialsSlot,
		&kDynamicCubemapsSlot, &kDynamicCubemapsCompositionSlot,
		&kHeightPyramidSlot, &kLlfStrictSlot, &kLlfRasterSlot, &kLlfForwardSlot, &kLlfLocalShadowSlot,
		&kRaindropSlot, &kSsgiCompositionSlot, &kSsgiSpecularSlot, &kSssConsumerSlot, &kScreenSpaceShadowsSlot,
		&kLandscapeDisplacementSlot, &kLandscapeSeamsSlot,
		&kTerrainBlendingObjectDepthSlot, &kTerrainBlendingLandSlot, &kTerrainBlendingReplaySlot, &kTerrainBlendingReplayVertexSlot, &kVanillaPbrEnvmapTableSlot,
		&kVanillaPbrAuthoredCubeSlot, &kVolumetricShadowsMapSlot, &kVolumetricShadowsLightsSlot,
		&kWaterCausticsSlot, &kWaterCausticsSamplerSlot, &kPrepassAuxSlot, &kPrepassRecordSlot,
		&kTruePBRRecordTableSlot, &kTruePBRGlintNoiseSlot, &kTruePBRDecalDrawSlot, &kTruePBRForwardDrawSlot,
		&kTruePBRForwardTexturesSlot, &kGBufferViewSlot, &kGBufferEnvironmentSlot, &kIblSHSlot, &kSsgiConsumerSlot,
		&kSkylightingProbeSlot, &kSkylightingShadowVisibilitySlot, &kSkylightingCoverageSlot, &kTerrainShadowsHeightSlot,
		&kLlfTiledSlot, &kGrassCollisionFieldSlot, &kGrassCollisionConstantsSlot, &kGrassWindSlot,
		&kLensSamplerSlot, &kBloomSamplerSlot, &kGradingLutSlot, &kExternalLutSlot, &kDisplayLutSlot,
		&kFinishingLutSlot, &kGradeCurveSlot, &kPostGradeSlot, &kPostInputsSlot, &kPostCompositeSlot,
		&kLocalExposureSlot, &kLocalExposureConstantsSlot, &kOpticsSlot, &kOpticsConstantsSlot, &kPostSceneSlot,
		&kGhostSlot, &kDiffractionSlot, &kDiffractionConstantsSlot, &kEffectOutputSlot, &kDropSceneSlot,
		&kDofGatherSlot
	};

	// Shader reflection sees one shader, never two owners of one binding.
	static_assert([] {
		for (const auto* block : kSlotTable)
			for (const auto* other : kSlotTable)
				if (block != other && block->exclusive && block->kind == SlotKind::kConstantBuffer && other->kind == block->kind &&
					(block->stages & other->stages) != 0 && block->first <= other->last() && other->first <= block->last())
					return false;
		return true;
	}(),
		"An exclusive constant buffer slot has a second owner");

	// Position in kSlotTable; kSlotTable.size() for an unlisted block.
	[[nodiscard]] constexpr std::size_t SlotTableIndex(const SlotBlock& a_block) noexcept
	{
		std::size_t index = 0;
		while (index < kSlotTable.size() && kSlotTable[index] != &a_block)
			++index;
		return index;
	}
}
