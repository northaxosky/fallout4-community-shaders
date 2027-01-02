#pragma once

#include "Render/FrameBuffer.h"
#include "Render/SharedFeatureData.h"

#include <array>
#include <limits>

namespace cs::render
{
	struct alignas(16) FrameDataCB
	{
		DirectX::XMFLOAT4X4 CameraView{}, CameraProj{}, CameraViewProj{};
		DirectX::XMFLOAT4X4 CameraViewProjUnjittered{}, CameraPreviousViewProjUnjittered{};
		DirectX::XMFLOAT4X4 CameraProjUnjittered{}, CameraProjUnjitteredInverse{};
		DirectX::XMFLOAT4X4 CameraViewInverse{}, CameraViewProjInverse{}, CameraProjInverse{};
		DirectX::XMFLOAT4 CameraPosAdjust{}, CameraPreviousPosAdjust{}, FrameParams{};
		DirectX::XMFLOAT4 DynamicResolutionParams1{}, DynamicResolutionParams2{};
	};
#define CS_FRAME_OFFSET(member, offset) static_assert(offsetof(FrameDataCB, member) == offset)
	CS_FRAME_OFFSET(CameraView, 0);
	CS_FRAME_OFFSET(CameraProj, 64);
	CS_FRAME_OFFSET(CameraViewProj, 128);
	CS_FRAME_OFFSET(CameraViewProjUnjittered, 192);
	CS_FRAME_OFFSET(CameraPreviousViewProjUnjittered, 256);
	CS_FRAME_OFFSET(CameraProjUnjittered, 320);
	CS_FRAME_OFFSET(CameraProjUnjitteredInverse, 384);
	CS_FRAME_OFFSET(CameraViewInverse, 448);
	CS_FRAME_OFFSET(CameraViewProjInverse, 512);
	CS_FRAME_OFFSET(CameraProjInverse, 576);
	CS_FRAME_OFFSET(CameraPosAdjust, 640);
	CS_FRAME_OFFSET(CameraPreviousPosAdjust, 656);
	CS_FRAME_OFFSET(FrameParams, 672);
	CS_FRAME_OFFSET(DynamicResolutionParams1, 688);
	CS_FRAME_OFFSET(DynamicResolutionParams2, 704);
#undef CS_FRAME_OFFSET
	static_assert(sizeof(FrameDataCB) == 720);

	struct alignas(16) SharedDataCB
	{
		std::array<DirectX::XMFLOAT4, 25> WaterData = [] {
			std::array<DirectX::XMFLOAT4, 25> water{};
			water.fill({ 1.0f, 1.0f, 1.0f, -2147483648.0f });
			return water;
		}();
		DirectX::XMFLOAT4 DirLightDirection{}, DirLightColor{}, SunDirection{}, SunColor{};
		DirectX::XMFLOAT4 MasserDirection{}, MasserColor{}, SecundaDirection{}, SecundaColor{};
		DirectX::XMFLOAT4 CameraData{}, BufferDim{};
		float Timer = 0.0f;
		std::uint32_t FrameCount = 0, FrameCountAlwaysActive = 0, InInterior = 0;
		std::uint32_t HasDirectionalShadows = 0, InMapMenu = 0, HideSky = 0;
		float MipBias = 0.0f;
		float WaterSystemHeight = -(std::numeric_limits<float>::max)();
		std::uint32_t PostWaterComposite = 0, ResetHistory = 0, TonemapOwner = 0;
		DirectX::XMFLOAT4 AmbientSHR{}, AmbientSHG{}, AmbientSHB{}, HDRData{};
		// FO4 has no pre-exposure; identity keeps ENABLE_LL Encode/Decode lossless.
		float PreExposure = 1.0f, RcpPreExposure = 1.0f, PreviousPreExposure = 1.0f, PreExposureHistoryRatio = 1.0f;
	};
#define CS_SHARED_OFFSET(member, offset) static_assert(offsetof(SharedDataCB, member) == offset)
	CS_SHARED_OFFSET(WaterData, 0);
	CS_SHARED_OFFSET(DirLightDirection, 400);
	CS_SHARED_OFFSET(DirLightColor, 416);
	CS_SHARED_OFFSET(SunDirection, 432);
	CS_SHARED_OFFSET(SunColor, 448);
	CS_SHARED_OFFSET(MasserDirection, 464);
	CS_SHARED_OFFSET(MasserColor, 480);
	CS_SHARED_OFFSET(SecundaDirection, 496);
	CS_SHARED_OFFSET(SecundaColor, 512);
	CS_SHARED_OFFSET(CameraData, 528);
	CS_SHARED_OFFSET(BufferDim, 544);
	CS_SHARED_OFFSET(Timer, 560);
	CS_SHARED_OFFSET(FrameCount, 564);
	CS_SHARED_OFFSET(FrameCountAlwaysActive, 568);
	CS_SHARED_OFFSET(InInterior, 572);
	CS_SHARED_OFFSET(HasDirectionalShadows, 576);
	CS_SHARED_OFFSET(InMapMenu, 580);
	CS_SHARED_OFFSET(HideSky, 584);
	CS_SHARED_OFFSET(MipBias, 588);
	CS_SHARED_OFFSET(WaterSystemHeight, 592);
	CS_SHARED_OFFSET(PostWaterComposite, 596);
	CS_SHARED_OFFSET(ResetHistory, 600);
	CS_SHARED_OFFSET(TonemapOwner, 604);
	CS_SHARED_OFFSET(AmbientSHR, 608);
	CS_SHARED_OFFSET(AmbientSHG, 624);
	CS_SHARED_OFFSET(AmbientSHB, 640);
	CS_SHARED_OFFSET(HDRData, 656);
	CS_SHARED_OFFSET(PreExposure, 672);
	CS_SHARED_OFFSET(RcpPreExposure, 676);
	CS_SHARED_OFFSET(PreviousPreExposure, 680);
	CS_SHARED_OFFSET(PreExposureHistoryRatio, 684);
#undef CS_SHARED_OFFSET
	static_assert(sizeof(SharedDataCB) == 688);

	struct alignas(16) FO4SharedDataCB
	{
		std::uint32_t DebugOwner = 0, DebugMode = 0, EnabledSSR = 0;
		float DeltaTime = 0.0f;
		DirectX::XMFLOAT4 DebugParams{};
		std::uint32_t EnabledDynamicCubemaps = 0;
		std::uint32_t EnabledWaterEffects = 0;
		std::uint32_t EnabledTerrainVariation = 0;
		std::uint32_t EnabledSkylighting = 0, EnabledScreenSpaceGI = 0;
		std::uint32_t EnabledUnifiedWater = 0;
		std::uint32_t EnabledScreenSpaceShadows = 0, EnabledVolumetricShadows = 0;
		// Engine DALC rows, so vanilla ambient replays exactly beside the linear SH.
		DirectX::XMFLOAT4 DirectionalAmbient[3]{};
		std::uint32_t EnabledLODBlending = 0, EnabledLightLimitFix = 0;
		std::uint32_t pad0 = 0;
		float WaterNormalMipBias = 0.0f;
		// BSDFComposite's fog sun glare color; w is its weight, zero when off.
		DirectX::XMFLOAT4 SunGlareColor{};
		std::uint32_t VanillaPBREnable = 0, VanillaPBREnableGGX = 0;
		float VanillaPBRRoughnessMultiplier = 1.0f, VanillaPBRSpecularRoughnessBlend = 0.0f;
		float VanillaPBRBaseF0Multiplier = 0.2f, VanillaPBRMinF0 = 0.0f;
		std::uint32_t VanillaPBRSplitScreen = 0;
		float VanillaPBRSplitPosition = 0.5f;
		std::uint32_t VanillaPBREnableEyeSpecialHandling = 0;
		std::uint32_t VanillaPBRSplitMode = 0, VanillaPBRLiveEnvironment = 0;
		std::uint32_t ShaderFixesFlags = 0;
		std::uint32_t EnabledGrassCollision = 0;
		float VanillaPBRMetalTint = 1.0f;
		std::uint32_t EnabledTruePBR = 0;
		std::uint32_t EnabledGrassWind = 0;
		float GrassSwayScale = 1.0f;
		// The storm wave clock over the engine's grass clock, now and last frame.
		float GrassStormTime = 1.0f, GrassStormTimePrevious = 1.0f;
		std::uint32_t EnabledGlobalIllumination = 0;
		// Towards the weather sun; DirLightDirection is the room's own indoors.
		DirectX::XMFLOAT4 SunGlareDirection{};
	};
	static_assert(sizeof(FO4SharedDataCB) == 240);
	static_assert(offsetof(FO4SharedDataCB, DebugOwner) == 0);
	static_assert(offsetof(FO4SharedDataCB, DebugMode) == 4);
	static_assert(offsetof(FO4SharedDataCB, EnabledSSR) == 8);
	static_assert(offsetof(FO4SharedDataCB, DeltaTime) == 12);
	static_assert(offsetof(FO4SharedDataCB, DebugParams) == 16);
	static_assert(offsetof(FO4SharedDataCB, EnabledDynamicCubemaps) == 32);
	static_assert(offsetof(FO4SharedDataCB, EnabledWaterEffects) == 36);
	static_assert(offsetof(FO4SharedDataCB, EnabledTerrainVariation) == 40);
	static_assert(offsetof(FO4SharedDataCB, EnabledSkylighting) == 44);
	static_assert(offsetof(FO4SharedDataCB, EnabledScreenSpaceGI) == 48);
	static_assert(offsetof(FO4SharedDataCB, EnabledUnifiedWater) == 52);
	static_assert(offsetof(FO4SharedDataCB, EnabledScreenSpaceShadows) == 56);
	static_assert(offsetof(FO4SharedDataCB, EnabledVolumetricShadows) == 60);
	static_assert(offsetof(FO4SharedDataCB, DirectionalAmbient) == 64);
	static_assert(offsetof(FO4SharedDataCB, EnabledLODBlending) == 112);
	static_assert(offsetof(FO4SharedDataCB, EnabledLightLimitFix) == 116);
	static_assert(offsetof(FO4SharedDataCB, WaterNormalMipBias) == 124);
	static_assert(offsetof(FO4SharedDataCB, SunGlareColor) == 128);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBREnable) == 144);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBREnableGGX) == 148);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRRoughnessMultiplier) == 152);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRSpecularRoughnessBlend) == 156);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRBaseF0Multiplier) == 160);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRMinF0) == 164);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRSplitScreen) == 168);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRSplitPosition) == 172);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBREnableEyeSpecialHandling) == 176);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRSplitMode) == 180);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRLiveEnvironment) == 184);
	static_assert(offsetof(FO4SharedDataCB, ShaderFixesFlags) == 188);
	static_assert(offsetof(FO4SharedDataCB, EnabledGrassCollision) == 192);
	static_assert(offsetof(FO4SharedDataCB, VanillaPBRMetalTint) == 196);
	static_assert(offsetof(FO4SharedDataCB, EnabledTruePBR) == 200);
	static_assert(offsetof(FO4SharedDataCB, EnabledGrassWind) == 204);
	static_assert(offsetof(FO4SharedDataCB, EnabledGlobalIllumination) == 220);
	static_assert(offsetof(FO4SharedDataCB, SunGlareDirection) == 224);

	[[nodiscard]] inline FrameDataCB PackFrameData(
		const engine::WorldCameraRecord& a_camera, DirectX::XMFLOAT2 a_ratio,
		DirectX::XMFLOAT2 a_previousRatio, float a_clampOffset) noexcept
	{
		using namespace DirectX;
		FrameDataCB data{};
		const auto pack = [](XMFLOAT4X4& a_dest, const XMFLOAT4X4& a_source) {
			XMStoreFloat4x4(&a_dest, XMMatrixTranspose(XMLoadFloat4x4(&a_source)));
		};
		// Upstream row_major matrices multiply column vectors.
		pack(data.CameraView, a_camera.View);
		pack(data.CameraProj, a_camera.Projection);
		pack(data.CameraViewProj, a_camera.ViewProjection);
		pack(data.CameraViewProjUnjittered, a_camera.ViewProjectionUnjittered);
		pack(data.CameraPreviousViewProjUnjittered, a_camera.PreviousViewProjectionUnjittered);
		pack(data.CameraProjUnjittered, a_camera.ProjectionUnjittered);
		pack(data.CameraProjUnjitteredInverse, a_camera.ProjectionUnjitteredInverse);
		pack(data.CameraViewInverse, a_camera.ViewInverse);
		pack(data.CameraViewProjInverse, a_camera.ViewProjectionInverse);
		pack(data.CameraProjInverse, a_camera.ProjectionInverse);
		data.CameraPosAdjust = a_camera.PosAdjust;
		data.CameraPreviousPosAdjust = a_camera.PreviousPosAdjust;
		data.CameraPreviousPosAdjust.w = a_clampOffset;
		// FO4 has no validated inverse-gamma source; x, z and w stay 0.
		data.FrameParams = {};
		// FO4: world view only; LLF GetClusterIndex collapses uv at y == 0.
		data.FrameParams.y = 1.0f;
		data.DynamicResolutionParams1 = { a_ratio.x, a_ratio.y, a_previousRatio.x, a_previousRatio.y };
		data.DynamicResolutionParams2 = { 1.0f / a_ratio.x, 1.0f / a_ratio.y,
			a_ratio.x - a_clampOffset, a_previousRatio.x - a_clampOffset };
		return data;
	}

	// Raw main depth for CameraViewProj, its inverse and CameraData only.
	inline void MapToNativeDepth(FrameDataCB& a_frame, SharedDataCB& a_shared) noexcept
	{
		constexpr float kScale = 1.01f;
		constexpr float kOffset = 0.01f;
		auto& project = a_frame.CameraViewProj.m;
		for (std::size_t column = 0; column < 4; ++column)
			project[2][column] = (project[2][column] + kOffset * project[3][column]) / kScale;
		for (auto& row : a_frame.CameraViewProjInverse.m) {
			row[3] -= kOffset * row[2];
			row[2] *= kScale;
		}
		auto& depth = a_shared.CameraData;
		depth.x += kOffset * depth.z;
		depth.z *= kScale;
	}
}
