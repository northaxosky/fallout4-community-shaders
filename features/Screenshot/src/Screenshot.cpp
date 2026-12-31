#include "Screenshot.h"

#include "HDRDisplay.h"
#include "Host/HostClient.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "RE/M/Main.h"
#include "RE/M/MenuControls.h"
#include "Render/Engine.h"
#include "Render/EngineCallSite.h"
#include "Render/FrameBoundary.h"
#include "Render/RenderHooks.h"
#include "Render/ScreenshotSites.h"
#include "ScreenshotFile.h"
#include "Utils/PathUtf8.h"

#include <array>
#include <cstring>

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.screenshot");

		// The game's own screenshot key, by the menu library's name.
		constexpr const char* kGameKey = "PrintScreen";

		// Non-blocking read; DXGI_ERROR_WAS_STILL_DRAWING while the copy is in flight.
		HRESULT ReadStaging(ID3D11DeviceContext& a_context, ID3D11Texture2D& a_staging,
			DXGI_FORMAT a_format, UINT a_width, UINT a_height, DirectX::ScratchImage& a_image)
		{
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (const HRESULT result = a_context.Map(&a_staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped); FAILED(result))
				return result == DXGI_ERROR_WAS_STILL_DRAWING ? result : E_FAIL;
			const auto unmap = [&](HRESULT a_result) {
				a_context.Unmap(&a_staging, 0);
				return a_result;
			};
			if (!mapped.pData || mapped.RowPitch == 0 || FAILED(a_image.Initialize2D(a_format, a_width, a_height, 1, 1)))
				return unmap(E_FAIL);
			const auto* destination = a_image.GetImage(0, 0, 0);
			if (!destination)
				return unmap(E_FAIL);
			// Never read past a short driver mapping; uncopied bytes stay black.
			const size_t rowBytes = std::min<size_t>(destination->rowPitch, mapped.RowPitch);
			const size_t mappedRows = mapped.DepthPitch != 0 ? mapped.DepthPitch / mapped.RowPitch : destination->height;
			const size_t rows = std::min<size_t>(destination->height, mappedRows);
			std::memset(a_image.GetPixels(), 0, a_image.GetPixelsSize());
			for (size_t row = 0; row < rows; ++row) {
				std::memcpy(a_image.GetPixels() + row * destination->rowPitch,
					static_cast<const uint8_t*>(mapped.pData) + row * mapped.RowPitch, rowBytes);
			}
			return unmap(S_OK);
		}

		struct QueueCheck
		{
			static bool thunk(RE::MenuControls* a_controls)
			{
				const bool queued = func(a_controls);
				Screenshot::GetSingleton()->OnQueueChecked(queued);
				return queued;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct TakeScreenShot
		{
			static void thunk(char* a_path, std::int32_t a_format, std::int32_t a_target)
			{
				if (!Screenshot::GetSingleton()->OnTakeScreenShot())
					func(a_path, a_format, a_target);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Resolves both before patching either, so the pair installs whole.
		bool InstallSites()
		{
			const auto queue = engine::ResolveCallSite(engine::screenshot::kSwapQueuedCheck);
			const auto take = engine::ResolveCallSite(engine::screenshot::kSwapTakeScreenShot);
			if (!queue || !take) {
				L->error("Screenshot hooks unavailable: {}", (queue ? take : queue).error());
				return false;
			}
			stl::write_thunk_call<QueueCheck>(*queue);
			stl::write_thunk_call<TakeScreenShot>(*take);
			return true;
		}
	}

	Screenshot* Screenshot::GetSingleton()
	{
		static Screenshot instance;
		return &instance;
	}

	void Screenshot::Load()
	{
		if (!engine::RegisterSceneFinal(*this, [this] { OnSceneFinal(); }) ||
			!render::RegisterPostSwap(*this, [this] { OnFrameBoundary(); })) {
			FailLoad("Screenshot needs the interface and frame boundary hooks.");
			return;
		}
		if (!InstallSites())
			FailLoad("Screenshot could not hook the engine screenshot step.");
	}

	std::expected<Screenshot::RequestId, Screenshot::CaptureRefusal> Screenshot::RequestCapture(Range a_range, bool a_interface)
	{
		if (!IsHealthy())
			return std::unexpected(CaptureRefusal{ "Screenshot feature is not loaded", "communityshaders.feature(action='list') shows Screenshot.loaded" });
		auto* controls = RE::MenuControls::GetSingleton();
		if (!controls || !controls->QueueScreenshot())
			return std::unexpected(CaptureRefusal{ "A screenshot is already queued", "Retry on the next frame" });
		const auto id = capture::NextRequestId();
		_requestedRange.store(a_range, std::memory_order_relaxed);
		_requestedInterface.store(a_interface, std::memory_order_relaxed);
		_requested.store(id, std::memory_order_release);
		return id;
	}

	void Screenshot::AddCaptureObserver(CaptureObserver a_observer)
	{
		_observers.Add(std::move(a_observer));
	}

	bool Screenshot::WantsInterface() const noexcept
	{
		if (_settings.captureWithoutInterface)
			return false;
		return _requested.load(std::memory_order_acquire) == 0 || _requestedInterface.load(std::memory_order_relaxed);
	}

	void Screenshot::OnSceneFinal()
	{
		if (!_queuedThisFrame) {
			if (_captureFrame && engine::GetFrameCount() - *_captureFrame > kIdleFrames) {
				_captureFrame.reset();
				_scene.reset();
				HDRDisplay::GetSingleton()->ReleaseCapture();
			}
			return;
		}
		_captureFrame = engine::GetFrameCount();
		if (WantsInterface())
			return;
		auto* frame = engine::GetRenderTargetTexture(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		auto* context = engine::GetImmediateContext();
		if (!frame || !context)
			return;
		D3D11_TEXTURE2D_DESC desc{};
		frame->GetDesc(&desc);
		if (!_scene || _scene->desc.Width != desc.Width || _scene->desc.Height != desc.Height || _scene->desc.Format != desc.Format) {
			try {
				// HDR Display encodes the copy, so it needs a view.
				_scene = buffer::CreateRenderSizeTexture(desc.Width, desc.Height, desc.Format, D3D11_BIND_SHADER_RESOURCE, "Screenshot/Scene");
			} catch (const std::exception& error) {
				L->error("Scene snapshot creation failed: {}", error.what());
				return;
			}
		}
		engine::CopyResourcePreservingOM(context, _scene->resource.get(), frame);
		_sceneKept = true;
	}

	ID3D11Texture2D* Screenshot::SelectSource(bool a_interface, Range a_range, bool& a_hdr)
	{
		auto* hdrDisplay = HDRDisplay::GetSingleton();
		const bool wantHdr = a_range == Range::kDisplay && hdrDisplay->IsHdrActive();
		if (!a_interface && !_sceneKept)
			L->warn("No interface-free frame was available; saving the full frame.");
		auto* scene = !a_interface && _sceneKept ? _scene->srv.get() : nullptr;
		// SDR with the interface is already in the engine's copy target.
		if (wantHdr || scene) {
			if (const auto* frame = hdrDisplay->ComposeCapture(wantHdr, scene)) {
				a_hdr = wantHdr;
				return frame->resource.get();
			}
		}
		a_hdr = false;
		return scene ? _scene->resource.get() : engine::GetRenderTargetTexture(RE::BSGraphics::RenderTargetID::kScreenshot);
	}

	std::span<const host::FeatureHotkey> Screenshot::GetHotkeys()
	{
		static const std::array hotkeys{
			host::FeatureHotkey{ "dearmodding.cs.screenshot.take", "Take Screenshot", kGameKey, [this] {
									if (const auto* controls = RE::MenuControls::GetSingleton(); controls && controls->QueueScreenshot())
										_keyPressed = true;
								} }
		};
		return hotkeys;
	}

	bool Screenshot::OwnsQueued()
	{
		// The menu misses Print Screen with a modifier held; the game does not.
		return std::exchange(_keyPressed, false) || _requested.load(std::memory_order_acquire) != 0 ||
		       host::HostClient::Get().HotkeyChord(GetHotkeys().front()) == kGameKey;
	}

	bool Screenshot::OnTakeScreenShot()
	{
		_queuedThisFrame = false;
		if (!OwnsQueued())
			return _settings.disableVanillaScreenshot;
		const bool captured = Capture();
		// A failed capture leaves the engine's file as the fallback.
		return captured && _settings.disableVanillaScreenshot;
	}

	bool Screenshot::Capture()
	{
		const bool interfaceShown = WantsInterface();
		const auto id = _requested.exchange(0, std::memory_order_acq_rel);
		// The hotkey carries no request and follows the display.
		const auto range = id != 0 ? _requestedRange.load(std::memory_order_relaxed) : Range::kDisplay;
		const auto fail = [&](std::string a_error) {
			Complete({ .id = id, .error = std::move(a_error) });
			return false;
		};
		auto* device = engine::GetDevice();
		auto* context = engine::GetImmediateContext();
		if (!device || !context)
			return fail("The renderer is not ready");

		const auto settings = _settings;
		bool hdr = false;
		auto* source = SelectSource(interfaceShown, range, hdr);
		if (!source)
			return fail("No frame was available to capture");

		D3D11_TEXTURE2D_DESC desc{};
		source->GetDesc(&desc);
		screenshot_settings::PixelRegion region{ 0, 0, desc.Width, desc.Height };
		if (settings.applyCropToScreenshot)
			region = screenshot_settings::CropRegion(settings.cropAspect, desc.Width, desc.Height);

		D3D11_TEXTURE2D_DESC stagingDesc = desc;
		stagingDesc.Width = region.width;
		stagingDesc.Height = region.height;
		stagingDesc.MipLevels = 1;
		stagingDesc.ArraySize = 1;
		stagingDesc.SampleDesc = { 1, 0 };
		stagingDesc.Usage = D3D11_USAGE_STAGING;
		stagingDesc.BindFlags = 0;
		stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		stagingDesc.MiscFlags = 0;
		Readback readback{ .format = desc.Format, .width = region.width, .height = region.height, .hdr = hdr, .id = id, .settings = settings };
		if (FAILED(device->CreateTexture2D(&stagingDesc, nullptr, readback.staging.put())))
			return fail("Could not create the readback texture");
		const D3D11_BOX box{ region.x, region.y, 0, region.x + region.width, region.y + region.height, 1 };
		context->CopySubresourceRegion(readback.staging.get(), 0, 0, 0, 0, source, 0, &box);
		readback.path = screenshot_file::BuildPath(settings.screenshotPath);
		_readbacks.push_back(std::move(readback));
		return true;
	}

	void Screenshot::OnFrameBoundary()
	{
		PollReadbacks();
		DrainCompletions();
		// Joins after the queue drains, so queued shots still save.
		if (const auto* main = RE::Main::GetSingleton(); main && main->quitGame)
			StopEncoder();
	}

	void Screenshot::PollReadbacks()
	{
		auto* context = engine::GetImmediateContext();
		if (!context)
			return;
		std::erase_if(_readbacks, [&](Readback& a_readback) {
			DirectX::ScratchImage image;
			const HRESULT result = ReadStaging(*context, *a_readback.staging, a_readback.format, a_readback.width, a_readback.height, image);
			if (result == DXGI_ERROR_WAS_STILL_DRAWING)
				return false;
			if (FAILED(result))
				Complete({ .id = a_readback.id, .path = a_readback.path, .error = "Could not read back the frame" });
			else
				Save(a_readback, std::move(image));
			return true;
		});
	}

	// Encoding and disk I/O stay off the render thread.
	void Screenshot::Save(const Readback& a_readback, DirectX::ScratchImage&& a_image)
	{
		EncodeJob work{
			.id = a_readback.id,
			.job = {
				.image = std::move(a_image),
				.path = a_readback.path,
				.hdr = a_readback.hdr,
				.hdrPngBitDepth = a_readback.settings.hdrPngBitDepth,
				.fixDiscordHdr = a_readback.settings.fixDiscordHdr,
				.copyToClipboard = a_readback.settings.copyToClipboard }
		};
		const auto fail = [&](std::string a_error) {
			Complete({ .id = work.id, .path = work.job.path, .error = std::move(a_error) });
		};
		if (_encoderStopped)
			return fail("The encoder has stopped for shutdown");
		try {
			if (!_encoder.joinable())
				_encoder = std::jthread([this](std::stop_token a_stop) { RunEncoder(a_stop); });
		} catch (const std::exception& error) {
			return fail(std::string("Could not start the encoder: ") + error.what());
		}
		{
			const std::scoped_lock lock{ _encodeMutex };
			_encodeQueue.push_back(std::move(work));
		}
		_encodeWake.notify_one();
	}

	void Screenshot::RunEncoder(std::stop_token a_stop)
	{
		// WIC needs COM on the encoding thread.
		const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
		for (;;) {
			EncodeJob work;
			{
				std::unique_lock lock{ _encodeMutex };
				_encodeWake.wait(lock, a_stop, [this] { return !_encodeQueue.empty(); });
				// Empty here means stop was requested and the queue is drained.
				if (_encodeQueue.empty())
					break;
				work = std::move(_encodeQueue.front());
				_encodeQueue.pop_front();
			}
			CaptureCompletion done{ .id = work.id, .path = work.job.path, .hdr = work.job.hdr, .error = screenshot_file::Save(work.job) };
			std::error_code ec;
			if (done.error.empty())
				done.bytes = std::filesystem::file_size(done.path, ec);
			Complete(std::move(done));
		}
		if (com)
			CoUninitialize();
	}

	void Screenshot::StopEncoder()
	{
		_encoderStopped = true;
		if (_encoder.joinable()) {
			_encoder.request_stop();
			_encoder.join();
		}
	}

	void Screenshot::Complete(CaptureCompletion a_completion)
	{
		const std::scoped_lock lock{ _completionMutex };
		_completions.push_back(std::move(a_completion));
	}

	void Screenshot::DrainCompletions()
	{
		std::vector<CaptureCompletion> done;
		{
			const std::scoped_lock lock{ _completionMutex };
			done.swap(_completions);
		}
		for (const auto& completion : done) {
			if (completion.error.empty()) {
				L->info("Saved screenshot to {}", util::PathToUtf8(completion.path));
				host::HostClient::Get().PostNotification(dmui::Severity::kSuccess,
					util::PathToUtf8(completion.path.filename()), 3.0f, "Screenshot saved");
			} else {
				L->error("Screenshot failed: {}", completion.error);
				host::HostClient::Get().PostNotification(dmui::Severity::kError,
					completion.error + "; see the log.", 5.0f, "Screenshot failed");
			}
			_observers.Notify(completion);
		}
	}

	void Screenshot::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);

		if (const ui::Section section{ "screenshot-capture", { .title = "Capture" } }; section) {
			const auto key = host::HostClient::Get().HotkeyChord(GetHotkeys().front());
			ui::DrawTextField({ "screenshot-key", { .label = "Screenshot key", .help = "To change it, open Settings in this menu and find Take Screenshot under Client hotkeys." } }, key.empty() ? "Not set" : key);
			if (ui::DrawButtonField({ "screenshot-take", { .label = "Take Screenshot Now", .help = "Saves the scene without this menu and the HUD." } }, "Take"))
				static_cast<void>(RequestCapture(Range::kDisplay, false));
			field(&Settings::captureWithoutInterface);
			field(&Settings::disableVanillaScreenshot);
		}

		if (const ui::Section section{ "screenshot-crop", { .title = "Crop" } }; section) {
			field(&Settings::applyCropToScreenshot);
			using screenshot_settings::CropAspect;
			const std::array aspects{
				ui::Option<CropAspect>{ CropAspect::kFullFrame, "Full frame" },
				ui::Option<CropAspect>{ CropAspect::k16x9, "16:9" },
				ui::Option<CropAspect>{ CropAspect::k21x9, "21:9" },
				ui::Option<CropAspect>{ CropAspect::k32x9, "32:9" },
				ui::Option<CropAspect>{ CropAspect::k4x3, "4:3" },
				ui::Option<CropAspect>{ CropAspect::k1x1, "1:1" }
			};
			field.Choice(&Settings::cropAspect, aspects);
		}

		if (const ui::Section section{ "screenshot-output", { .title = "Output" } }; section) {
			field(&Settings::screenshotPath);
			if (ui::DrawButtonField({ "screenshot-folder", { .label = "Screenshot Folder" } }, "Open")) {
				const auto folder = screenshot_file::ResolveFolder(_live.Draft().screenshotPath);
				std::error_code ec;
				std::filesystem::create_directories(folder, ec);
				Menu::OpenPath(folder, DMUI_EXTERNAL_TARGET_DIRECTORY);
			}
			field(&Settings::copyToClipboard);
			if (HDRDisplay::GetSingleton()->IsHdrActive()) {
				field(&Settings::hdrPngBitDepth, { .format = "%d-bit", .clamp = true });
				field(&Settings::fixDiscordHdr);
			} else {
				ui::Text("HDR PNG options appear while HDR output is on.", { .tone = ui::Tone::kDisabled });
			}
		}
	}

	namespace
	{
		cs::AutoRegister<Screenshot> _autoRegister;
	}
}
