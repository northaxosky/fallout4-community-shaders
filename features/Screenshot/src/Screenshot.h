#pragma once

#include "Capture/CaptureContract.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "ScreenshotFile.h"
#include "ScreenshotSettings.h"
#include "Utils/CSBuffer.h"

#include <DirectXTex.h>

#include <Windows.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace cs::features
{
	// Saves the engine's screenshot request as a PNG.
	class Screenshot : public Feature
	{
	public:
		using Settings = screenshot_settings::Settings;
		using RequestId = capture::RequestId;
		using CaptureRefusal = capture::Refusal;

		enum class Range : std::uint8_t
		{
			kDisplay,  // HDR10 while HDR output is on
			kSdr
		};

		struct CaptureCompletion
		{
			RequestId id{};
			std::filesystem::path path;
			std::uint64_t bytes{};
			bool hdr = false;
			std::string error;
		};

		using Observers = capture::ObserverList<CaptureCompletion>;
		using CaptureObserver = Observers::Observer;

		static Screenshot* GetSingleton();

		std::string_view GetName() const override { return "Screenshot"; }
		std::string_view GetDisplayName() const override { return "Screenshot"; }
		bool SupportsEnableToggle() const override { return false; }
		std::string GetCategory() const override { return FeatureCategories::kUtility; }
		std::string GetFeatureSummary() const override
		{
			return "Screenshots with HDR, cropping and copy to clipboard.";
		}

		void Load() override;
		void DrawSettings() override;
		std::span<const host::FeatureHotkey> GetHotkeys() override;

		// Queues the engine screenshot; the completion carries the id.
		[[nodiscard]] std::expected<RequestId, CaptureRefusal> RequestCapture(Range a_range = Range::kDisplay, bool a_interface = true);
		// Runs on the main thread, after Main::Swap.
		void AddCaptureObserver(CaptureObserver a_observer);

		// Engine hooks, on the render thread inside Main::Swap.
		void OnQueueChecked(bool a_queued) noexcept
		{
			_queuedThisFrame = a_queued;
			_sceneKept = false;
		}
		// False when the engine should still write its own file.
		[[nodiscard]] bool OnTakeScreenShot();

	private:
		Screenshot() = default;

		struct Readback
		{
			winrt::com_ptr<ID3D11Texture2D> staging;
			DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
			UINT width = 0;
			UINT height = 0;
			std::filesystem::path path;
			bool hdr = false;
			RequestId id{};
			Settings settings;
		};

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Whether the queued capture shows the HUD and menus.
		[[nodiscard]] bool WantsInterface() const noexcept;
		// Before the interface draws: keeps the scene when the capture excludes it.
		void OnSceneFinal();
		void OnFrameBoundary();
		// Whether the queued capture is this feature's to save.
		[[nodiscard]] bool OwnsQueued();
		[[nodiscard]] bool Capture();
		[[nodiscard]] ID3D11Texture2D* SelectSource(bool a_interface, Range a_range, bool& a_hdr);
		void PollReadbacks();
		void Save(const Readback& a_readback, DirectX::ScratchImage&& a_image);
		void RunEncoder(std::stop_token a_stop);
		void StopEncoder();
		void Complete(CaptureCompletion a_completion);
		void DrainCompletions();

		settings::LiveSettings<screenshot_settings::kSchema> _live;
		const Settings& _settings = _live.Get();
		// Render thread only.
		bool _queuedThisFrame = false;
		bool _keyPressed = false;
		std::unique_ptr<buffer::Texture2D> _scene;
		bool _sceneKept = false;
		// The capture targets are screen size, so idle ones are freed.
		static constexpr std::uint32_t kIdleFrames = 600;
		std::optional<std::uint32_t> _captureFrame;
		std::vector<Readback> _readbacks;
		// Both are stored before the id that publishes them.
		std::atomic<Range> _requestedRange{ Range::kDisplay };
		std::atomic_bool _requestedInterface{ true };
		std::atomic<RequestId> _requested{ 0 };
		std::mutex _completionMutex;
		std::vector<CaptureCompletion> _completions;
		Observers _observers;

		struct EncodeJob
		{
			RequestId id{};
			screenshot_file::Job job;
		};
		std::mutex _encodeMutex;
		std::condition_variable_any _encodeWake;
		std::deque<EncodeJob> _encodeQueue;
		// Started on the first save; main thread only.
		std::jthread _encoder;
		bool _encoderStopped = false;
	};
}
