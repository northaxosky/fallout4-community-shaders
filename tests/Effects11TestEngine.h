#pragma once

#include "Render/FrameBuffer.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"

#include <d3d11.h>
#include <winrt/base.h>

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The Effects11 chain reads the game through CommonLibF4 singletons and F4CS accessors. Offline both are test memory: the
// Address Library lookup resolves the singletons the chain reads to the objects below, and the accessors return these values.
namespace cs::tests::effects11
{
	struct World
	{
		winrt::com_ptr<ID3D11Device> device;
		winrt::com_ptr<ID3D11DeviceContext> context;

		std::filesystem::path userDirectory;
		std::function<void(std::string_view)> observePass;

		std::optional<engine::WorldCameraRecord> camera;
		render::FrameState frame;
		render::RenderResolution resolution;

		std::uint32_t currentWeather = 0;
		std::uint32_t previousWeather = 0;
		float transition = 1.0f;
		std::optional<float> hour = 13.0f;
		bool interior = false;
		bool skylessInterior = false;
		bool skyHidden = false;
		std::optional<std::array<float, 3>> sunDirection;
		float sunVisibility = 0.0f;

		// Parent cell of the player: 0 world and 0 location leave the player without a cell.
		bool hasCell = false;
		std::uint32_t worldSpace = 0;
		std::uint32_t location = 0;
		std::uint32_t lightingTemplate = 0;
	};

	World& GetWorld();

	// Creates the test device (WARP by default) and publishes it, the screen size and the singletons through the engine structures.
	void CreateEngine(std::uint32_t a_screenWidth, std::uint32_t a_screenHeight, bool a_hardware = false);
	// BSGraphics::State::frameCount and FrameState::engineFrame.
	void SetEngineFrame(std::uint32_t a_frame);
	void SetFieldOfView(float a_fieldOfView);
	// The image-space manager's end-of-frame data; null removes the manager.
	struct ImageSpace
	{
		float autoExposureMax, autoExposureMin, middleGray, tonemapE, bloomThreshold, bloomScale;
		float saturation, brightness, contrast;
		float tintAmount, tint[3];
		float fadeAmount;
	};
	void SetImageSpace(const ImageSpace* a_data);

	// Every line the feature logged, as "level text".
	std::vector<std::string> TakeLog();
	void WriteLog(const std::filesystem::path& a_path);
	// Address Library IDs the chain asked for that have no test object.
	const std::vector<std::uint64_t>& UnmappedIds();
}
