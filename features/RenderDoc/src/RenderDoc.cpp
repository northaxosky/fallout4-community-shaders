#include "RenderDoc.h"

#include <renderdoc_app.h>

#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <system_error>

#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "REX/CONVERT.h"
#include "Render/FrameBoundary.h"
#include "Telemetry/Telemetry.h"
#include "Utils/F4SEUserDirectory.h"
#include "Utils/PathUtf8.h"
#include "Utils/ShaderCache/ShaderRecipe.h"

namespace cs::features
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.renderdoc");

		constexpr char kPerformanceWarning[] =
			"RenderDoc is loaded and slows the game a lot. Turn it off in Advanced and restart.";
	}

	using renderdoc_settings::kEngineD3D11Target;
	using renderdoc_settings::kTemporalD3D12Target;

	RenderDoc* RenderDoc::GetSingleton()
	{
		static RenderDoc singleton;
		return &singleton;
	}

	namespace
	{
		std::string RuntimeName()
		{
			switch (REX::FModule::GetRuntimeIndex()) {
			case REX::FModule::Runtime::kOG:
				return "OG";
			case REX::FModule::Runtime::kNG:
				return "NG";
			default:
				return "AE";
			}
		}

		std::string_view CaptureTargetConfigName(RenderDoc::CaptureTarget a_target)
		{
			switch (a_target) {
			case RenderDoc::CaptureTarget::kTemporalD3D12:
				return kTemporalD3D12Target;
			case RenderDoc::CaptureTarget::kEngineD3D11:
			default:
				return kEngineD3D11Target;
			}
		}

		const char* CaptureTargetDisplayName(RenderDoc::CaptureTarget a_target)
		{
			switch (a_target) {
			case RenderDoc::CaptureTarget::kTemporalD3D12:
				return "Temporal D3D12";
			case RenderDoc::CaptureTarget::kEngineD3D11:
			default:
				return "Engine D3D11";
			}
		}

		std::filesystem::path ExpandPathEnvironment(const std::wstring& a_configured)
		{
			const auto requiredSize = REX::W32::ExpandEnvironmentStringsW(a_configured.c_str(), nullptr, 0);
			if (requiredSize == 0)
				throw std::system_error(static_cast<int>(REX::W32::GetLastError()), std::system_category());

			std::wstring expanded(requiredSize, L'\0');
			const auto expandedSize = REX::W32::ExpandEnvironmentStringsW(
				a_configured.c_str(), expanded.data(), requiredSize);
			if (expandedSize == 0)
				throw std::system_error(static_cast<int>(REX::W32::GetLastError()), std::system_category());
			if (expandedSize > requiredSize)
				throw std::runtime_error("environment changed during path expansion");

			expanded.resize(expandedSize - 1);
			return expanded;
		}

		// FO4: the registered .rdc handler locates renderdoc.dll beside qrenderdoc.exe.
		std::filesystem::path InstalledRuntimePath()
		{
			constexpr auto* key = L"RenderDoc.RDCCapture.1\\shell\\open\\command";
			DWORD bytes = 0;
			if (::RegGetValueW(HKEY_CLASSES_ROOT, key, nullptr, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) == ERROR_SUCCESS) {
				std::wstring command(bytes / sizeof(wchar_t), L'\0');
				if (::RegGetValueW(HKEY_CLASSES_ROOT, key, nullptr, RRF_RT_REG_SZ, nullptr, command.data(), &bytes) == ERROR_SUCCESS &&
					command.starts_with(L'"')) {
					const std::filesystem::path editor(command.substr(1, command.find(L'"', 1) - 1));
					if (editor.is_absolute())
						return editor.parent_path() / L"renderdoc.dll";
				}
			}
			return ExpandPathEnvironment(L"%ProgramFiles%\\RenderDoc\\renderdoc.dll");
		}

		std::filesystem::path ResolveRuntimePath(const std::string& a_configured)
		{
			if (a_configured.empty())
				return InstalledRuntimePath();
			std::wstring configured;
			if (!REX::UTF8_TO_UTF16(a_configured, configured))
				throw std::invalid_argument("DLL path is not valid UTF-8");
			return std::filesystem::absolute(ExpandPathEnvironment(configured)).lexically_normal();
		}

		std::filesystem::path ExpandCaptureFolderEnvironment(const std::string& a_configured)
		{
			std::wstring configured;
			if (!REX::UTF8_TO_UTF16(a_configured, configured)) {
				L->warn("Failed to decode RenderDoc capture folder as UTF-8; using it without environment expansion");
				return a_configured;
			}

			try {
				return ExpandPathEnvironment(configured);
			} catch (const std::exception&) {
				L->warn("Failed to expand environment variables in RenderDoc capture folder; using the configured path");
				return configured;
			}
		}

		std::optional<std::filesystem::path> ResolveCaptureFolder(const std::string& a_configured)
		{
			// FO4: captures follow the F4SE save-folder identity rather than the game Data tree.
			if (!a_configured.empty()) {
				return ExpandCaptureFolderEnvironment(a_configured);
			}

			auto path = cs::util::F4SEUserDirectory();
			if (path.empty()) {
				return std::nullopt;
			}
			path /= "FO4CommunityShaders/captures";
			return path;
		}

	}

	void RenderDoc::Load()
	{
		L->info("Settings: dll={} folder={} capture_frame_count={} capture_target={} capture={} alternate_capture={}",
			_settings.dllPath, _settings.captureFolder,
			_settings.captureFrameCount,
			CaptureTargetConfigName(_settings.captureTarget),
			_settings.captureHotkey, _settings.multiCaptureHotkey);

		// FO4: startup feature loading is the only runtime enable switch.
		std::string error;
		if (!TryLoadRuntime(error))
			FailLoad(std::move(error));

		if (!render::RegisterPostSwap(*this, [this] { OnFrameBoundary(); }))
			L->error("RenderDoc frame boundary registration failed; captures unavailable");
	}

	bool RenderDoc::TryLoadRuntime(std::string& a_error)
	{
		if (_api)
			return true;
		if (_attemptedLoad)
			return false;
		_attemptedLoad = true;

		if (!ResolveCapturePath(a_error))
			return false;

		std::filesystem::path path;
		try {
			path = ResolveRuntimePath(_settings.dllPath);
		} catch (const std::exception& error) {
			a_error = std::format("RenderDoc runtime path resolution failed for settings.dll_path '{}': {}", _settings.dllPath, error.what());
			return false;
		}
		const auto pathUtf8 = util::PathToUtf8(path);
		// Post-D3D loading can crash.
		_module = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
		if (!_module) {
			const auto error = GetLastError();
			auto reason = std::system_category().message(static_cast<int>(error));
			reason.erase(reason.find_last_not_of("\r\n") + 1);
			a_error = std::format("RenderDoc runtime load failed for '{}': LoadLibraryExW error {} ({})", pathUtf8, error, reason);
			return false;
		}

		auto getApi = reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(_module, "RENDERDOC_GetAPI"));
		if (!getApi) {
			a_error = std::format("RenderDoc runtime load failed for '{}': missing RENDERDOC_GetAPI export", pathUtf8);
			FreeLibrary(_module);
			_module = nullptr;
			return false;
		}

		if (getApi(eRENDERDOC_API_Version_1_7_0, reinterpret_cast<void**>(&_api)) != 1 || !_api) {
			a_error = std::format("RenderDoc runtime load failed for '{}': RENDERDOC_GetAPI rejected API version 1.7.0", pathUtf8);
			_api = nullptr;
			FreeLibrary(_module);
			_module = nullptr;
			return false;
		}

		_api->MaskOverlayBits(eRENDERDOC_Overlay_None, eRENDERDOC_Overlay_None);
		_api->SetCaptureKeys(nullptr, 0);

		// Without NvAPI passthrough the driver removes the device at the first Present.
		if (_api->SetCaptureOptionU32(
				eRENDERDOC_Option_AllowUnsupportedVendorExtensions, 0x10DE) != 1)
			L->warn("renderdoc.dll rejected NvAPI passthrough; captures may remove the device");

		ApplyCapturePath();
		_captures.Attach(_api);
		_captureCount.store(_captures.Count(), std::memory_order_relaxed);
		shader_cache::SetDebugCompile(_settings.unoptimizedShaders ? shader_cache::DebugCompile::kUnoptimized : shader_cache::DebugCompile::kOptimized);
		L->info("RenderDoc runtime loaded from '{}'", pathUtf8);
		return true;
	}

	bool RenderDoc::ResolveCapturePath(std::string& a_error)
	{
		auto folder = ResolveCaptureFolder(_settings.captureFolder);
		if (!folder) {
			a_error = "Failed to resolve the Documents folder for RenderDoc captures";
			return false;
		}
		_resolvedCaptureFolder = std::move(*folder);
		_resolvedCaptureFolderUtf8 = util::PathToUtf8(_resolvedCaptureFolder);
		return true;
	}

	void RenderDoc::ApplyCapturePath()
	{
		if (!_api)
			return;

		if (std::string error; !ResolveCapturePath(error)) {
			L->warn("{}; keeping the previous capture folder", error);
			return;
		}
		L->info("RenderDoc capture folder: {}", _resolvedCaptureFolderUtf8);

		std::error_code ec;
		std::filesystem::create_directories(_resolvedCaptureFolder, ec);
		if (ec)
			L->warn("Failed to prepare RenderDoc capture folder: {}", ec.message());
		_captures.SetDirectory(_resolvedCaptureFolder);
		// FO4: runtime identity comes from CommonLibF4; the session stamp keeps names unique.
		static const auto sessionStart = std::chrono::current_zone()->to_local(
			std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
		auto pathTemplate = util::PathToUtf8(_resolvedCaptureFolder /
											 std::format("Fallout4_{}_{}_{:%Y%m%d_%H%M%S}", RuntimeName(), REX::FModule::GetCurrentModule().GetFileVersion().string("."), sessionStart));
		_api->SetCaptureFilePathTemplate(pathTemplate.c_str());
	}

	std::optional<RenderDoc::CaptureRefusal> RenderDoc::CheckCaptureDiskSpace(int a_frames) const
	{
		try {
			if (!_captures.HasSufficientDiskSpace(a_frames)) {
				const auto requiredMiB = renderdoc::RequiredSpaceBytes(a_frames) / (1024 * 1024);
				return CaptureRefusal{
					std::format("at least {} MiB free required in {}", requiredMiB, _resolvedCaptureFolderUtf8),
					"free disk space or change the capture folder"
				};
			}
		} catch (const std::filesystem::filesystem_error& e) {
			return CaptureRefusal{
				std::format("disk check failed for {}: {}", _resolvedCaptureFolderUtf8, e.what()),
				"check that the capture folder exists and is writable"
			};
		}
		return std::nullopt;
	}

	RenderDoc::CaptureBinding RenderDoc::GetCaptureBinding(CaptureTarget a_target) const
	{
		std::scoped_lock lock(_captureTargetMutex);
		CaptureBinding binding;
		switch (a_target) {
		case CaptureTarget::kTemporalD3D12:
			binding.device.copy_from(_device12.get());
			binding.window = _window12;
			break;
		case CaptureTarget::kEngineD3D11:
		default:
			binding.device.copy_from(_device11.get());
			binding.window = _window11;
			break;
		}
		return binding;
	}

	bool RenderDoc::CaptureTargetAvailable() const noexcept
	{
		switch (_settings.captureTarget) {
		case CaptureTarget::kTemporalD3D12:
			return _d3d12TargetAvailable.load(std::memory_order_acquire);
		case CaptureTarget::kEngineD3D11:
		default:
			return _d3d11TargetAvailable.load(std::memory_order_acquire);
		}
	}

	void RenderDoc::ApplyPendingComments()
	{
		if (!_api)
			return;

		const auto count = _captures.Count();
		if (count != _captureCount.load(std::memory_order_relaxed))
			_captures.Poll(BuildAutomaticCaptureComments());
		_captureCount.store(count, std::memory_order_relaxed);
	}

	std::string RenderDoc::BuildAutomaticCaptureComments(std::string_view a_userComments) const
	{
		// FO4: the host supplies identity and loaded-feature metadata to the capture service.
		auto comments = std::format("Fallout 4 {} {}\nCommunity Shaders {}\n",
			RuntimeName(), REX::FModule::GetCurrentModule().GetFileVersion().string("."), Plugin::VERSION.string("."));
		std::vector<std::string> features;
		for (const auto* feature : FeatureManager::Get().GetAll()) {
			if (feature->IsLoaded())
				features.push_back(std::format("{} ({})", feature->GetName(), Plugin::VERSION.string(".")));
		}
		std::ranges::sort(features);
		if (!features.empty()) {
			comments += "Enabled Features:\n";
			for (const auto& feature : features)
				comments += std::format("- {}\n", feature);
		}
		if (!a_userComments.empty())
			comments += std::format("\nUser Comments:\n{}", a_userComments);
		return comments;
	}

	void RenderDoc::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("loaded", _api != nullptr)
			.Field("attempted", _attemptedLoad)
			.Field(
				"capture_target",
				CaptureTargetConfigName(_settings.captureTarget))
			.Field("capture_target_available", CaptureTargetAvailable())
			.Field(
				"engine_d3d11_available",
				_d3d11TargetAvailable.load(std::memory_order_relaxed))
			.Field(
				"temporal_d3d12_available",
				_d3d12TargetAvailable.load(std::memory_order_relaxed))
			.Field("captures", static_cast<std::int64_t>(_captureCount.load(std::memory_order_relaxed)))
			.Field("capture_frames", static_cast<std::int64_t>(_settings.captureFrameCount))
			.Field("folder", _resolvedCaptureFolderUtf8);
	}

	std::expected<RenderDoc::RequestId, RenderDoc::CaptureRefusal> RenderDoc::RequestCapture(const CaptureRequest& a_request)
	{
		if (!_api) {
			return std::unexpected(CaptureRefusal{
				"RenderDoc runtime is not loaded",
				"install RenderDoc or fix dll_path, then restart with the feature loaded" });
		}
		if (a_request.frames < static_cast<std::uint32_t>(renderdoc::kMinCaptureFrameCount) ||
			a_request.frames > static_cast<std::uint32_t>(renderdoc::kMaxCaptureFrameCount)) {
			return std::unexpected(CaptureRefusal{
				std::format("frames must be {}-{}", renderdoc::kMinCaptureFrameCount, renderdoc::kMaxCaptureFrameCount),
				{} });
		}
		auto binding = GetCaptureBinding(a_request.target);
		if (!binding.device || !binding.window) {
			return std::unexpected(CaptureRefusal{
				std::format("capture target unavailable: {}", CaptureTargetDisplayName(a_request.target)),
				a_request.target == CaptureTarget::kTemporalD3D12 ?
					"the D3D12 target exists only in Frame Generation sessions outside exclusive fullscreen" :
					"the engine D3D11 device binds at startup; retry once the game has finished loading" });
		}
		if (auto refusal = CheckCaptureDiskSpace(static_cast<int>(a_request.frames)))
			return std::unexpected(std::move(*refusal));

		std::scoped_lock lock(_captureMutex);
		if (_active || _awaited) {
			return std::unexpected(CaptureRefusal{
				"another capture is still in flight",
				"wait for its completion event before requesting the next" });
		}
		if (!_comments.Empty())
			_captures.QueueComments(BuildAutomaticCaptureComments(_comments.Take()));
		const auto id = capture::NextRequestId();
		_active = ActiveCapture{ .id = id, .request = a_request, .binding = std::move(binding) };
		_annotationForce.emplace();
		return id;
	}

	void RenderDoc::AddCaptureObserver(CaptureObserver a_observer)
	{
		_observers.Add(std::move(a_observer));
	}

	void RenderDoc::Complete(CaptureCompletion a_completion)
	{
		{
			std::scoped_lock lock(_captureMutex);
			_annotationForce.reset();
		}
		if (a_completion.error.empty())
			L->info("Capture {} finished: {} files", a_completion.id, a_completion.captures.size());
		else
			L->warn("Capture {} failed: {}", a_completion.id, a_completion.error);
		_observers.Notify(a_completion);
	}

	void RenderDoc::OnGameFramePresented()
	{
		if (!_api)
			return;
		std::optional<CaptureCompletion> failure;
		{
			std::scoped_lock lock(_captureMutex);
			if (!_active)
				return;
			auto& capture = *_active;
			auto* device = capture.binding.device.get();
			if (!capture.started) {
				capture.countBefore = _captures.Count();
				capture.remaining = capture.request.frames;
				capture.started = true;
				// Behind the D3D12 presenter the window's swap chain belongs to D3D12.
				if (capture.request.target == CaptureTarget::kEngineD3D11 && _d3d12TargetAvailable.load(std::memory_order_acquire))
					capture.binding.window = nullptr;
				_api->StartFrameCapture(device, capture.binding.window);
				return;
			}
			// One file per frame, as the multi-frame hotkey has always produced.
			if (!_api->EndFrameCapture(device, capture.binding.window)) {
				failure = CaptureCompletion{ capture.id, capture.request.target, capture.request.frames, {}, "RenderDoc could not end the capture" };
				_active.reset();
			} else if (--capture.remaining) {
				_api->StartFrameCapture(device, capture.binding.window);
			} else {
				_awaited = AwaitedFiles{
					.id = capture.id,
					.request = capture.request,
					.countBefore = capture.countBefore,
					.files = std::vector<renderdoc::CaptureFile>(capture.request.frames),
					.lastChange = std::chrono::steady_clock::now()
				};
				_active.reset();
			}
		}
		if (failure)
			Complete(std::move(*failure));
	}

	void RenderDoc::PollCaptureCompletion()
	{
		std::optional<CaptureCompletion> done;
		{
			std::scoped_lock lock(_captureMutex);
			if (!_awaited)
				return;
			auto& awaited = *_awaited;
			const auto now = std::chrono::steady_clock::now();
			const auto listed = _captures.Count();
			bool complete = true;
			for (std::size_t i = 0; i < awaited.files.size(); ++i) {
				auto& file = awaited.files[i];
				if (file.path.empty() && listed > awaited.countBefore + i) {
					file.path = util::PathFromUtf8(_captures.PathUtf8(awaited.countBefore + static_cast<std::uint32_t>(i)));
					awaited.lastChange = now;
				}
				std::error_code error;
				const auto bytes = file.path.empty() ? std::uintmax_t{} : std::filesystem::file_size(file.path, error);
				if (!error && bytes != file.bytes) {
					file.bytes = bytes;
					awaited.lastChange = now;
				}
				complete = complete && !file.path.empty() && file.bytes > 0;
			}
			CaptureCompletion completion{ awaited.id, awaited.request.target, awaited.request.frames, {}, {} };
			if (complete && now - awaited.lastChange >= kCaptureFileStableFor) {
				completion.captures = awaited.files;
				done = std::move(completion);
			} else if (now - awaited.lastChange >= kCaptureFileTimeout) {
				completion.error = complete ? "capture files did not finish writing" : "RenderDoc did not report every capture file";
				done = std::move(completion);
			}
			if (done)
				_awaited.reset();
		}
		if (done)
			Complete(std::move(*done));
	}

	void RenderDoc::TriggerCapture()
	{
		// Failed startup loads require a restart.
		if (!_api) {
			L->warn("RenderDoc runtime not loaded; install RenderDoc or fix dll_path, then restart with the feature loaded");
			return;
		}
		const auto frameCount = _settings.captureFrameCount;
		const auto request = RequestCapture({ _settings.captureTarget, static_cast<std::uint32_t>(frameCount) });
		if (!request) {
			L->warn("RenderDoc capture aborted: {}", request.error().message);
			cs::Menu::ShowToast(
				std::format("RenderDoc capture aborted: {}", request.error().message),
				4.0f,
				dmui::Severity::kWarning,
				"RenderDoc");
			return;
		}

		L->info("Capture {} requested for {}: {} frames", *request, CaptureTargetDisplayName(_settings.captureTarget), frameCount);
	}

	void RenderDoc::TriggerMultiFrameCapture()
	{
		TriggerCapture();
	}

	void RenderDoc::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		{
			std::scoped_lock lock(_captureTargetMutex);
			_device11.copy_from(a_device);
			_d3d11TargetAvailable.store(
				_device11 && _window11,
				std::memory_order_release);
		}
	}

	std::string RenderDoc::GetStartupNotice() const
	{
		if (!_api)
			return {};
		return kPerformanceWarning;
	}

	void RenderDoc::OnFrameBoundary()
	{
		ApplyPendingComments();
		// Behind the D3D12 presenter, its present is the game-frame boundary.
		if (!_d3d12TargetAvailable.load(std::memory_order_acquire))
			OnGameFramePresented();
		PollCaptureCompletion();
	}

	void RenderDoc::BindD3D11CaptureTarget(
		ID3D11Device* a_device,
		HWND a_window)
	{
		{
			std::scoped_lock lock(_captureTargetMutex);
			_device11.copy_from(a_device);
			_window11 = a_window;
			_d3d11TargetAvailable.store(
				_device11 && _window11,
				std::memory_order_release);
		}
	}

	void RenderDoc::BindD3D12CaptureTarget(
		ID3D12Device* a_device,
		HWND a_window)
	{
		{
			std::scoped_lock lock(_captureTargetMutex);
			_device12.copy_from(a_device);
			_window12 = a_window;
			_d3d12TargetAvailable.store(
				_device12 && _window12,
				std::memory_order_release);
		}
	}

	void RenderDoc::UnbindD3D12CaptureTarget(ID3D12Device* a_device)
	{
		{
			std::scoped_lock lock(_captureTargetMutex);
			if (a_device && _device12.get() != a_device)
				return;
			_d3d12TargetAvailable.store(false, std::memory_order_release);
			_window12 = nullptr;
			_device12 = nullptr;
		}
		std::optional<CaptureCompletion> lost;
		{
			std::scoped_lock lock(_captureMutex);
			if (_active && _active->request.target == CaptureTarget::kTemporalD3D12) {
				lost = CaptureCompletion{ _active->id, _active->request.target, _active->request.frames, {}, "the temporal D3D12 target went away" };
				_active.reset();
			}
		}
		if (lost)
			Complete(std::move(*lost));
	}

	void RenderDoc::DrawSettings()
	{
		// FO4: visible controls and native dialogs are owned by the forwarding host.
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);

		const bool d3d11Available =
			_d3d11TargetAvailable.load(std::memory_order_acquire);
		const bool d3d12Available =
			_d3d12TargetAvailable.load(std::memory_order_acquire);
		const std::array captureTargets{
			ui::Option<CaptureTarget>{
				CaptureTarget::kEngineD3D11,
				d3d11Available ? "Engine D3D11" : "Engine D3D11 - unavailable",
				d3d11Available },
			ui::Option<CaptureTarget>{
				CaptureTarget::kTemporalD3D12,
				d3d12Available ? "Temporal D3D12" : "Temporal D3D12 - unavailable",
				d3d12Available }
		};
		if (const ui::Section section{ "renderdoc-settings", { .title = "Capture Settings" } }; section) {
			field.Choice(&Settings::captureTarget, captureTargets, { .label = "Capture target" });
			if (!CaptureTargetAvailable())
				ui::Text("Selected capture target is unavailable.", { .tone = ui::Tone::kDisabled, .wrap = true });

			field(&Settings::dllPath, { .label = "DLL path" });
			field(&Settings::captureFolder, { .label = "Capture folder" });
			field(&Settings::unoptimizedShaders, { .label = "Unoptimized shaders" });

			field(&Settings::captureFrameCount);
			ui::DrawTextField({ "renderdoc-required-space", { .label = "Required free space" } },
				std::format("{} MiB", renderdoc::RequiredSpaceBytes(_live.Draft().captureFrameCount) / (1024 * 1024)));

			// Not persisted: the text is embedded in the next capture, then cleared.
			ui::DrawField(
				{ "renderdoc-comments", { .label = "Comments", .help = "Embedded in the next .rdc." } },
				!_comments.Empty(),
				[&] { return ui::TextInput("value", _comments, { .maxBytes = 1023, .lines = 3 }); },
				[&] { _comments.Replace({}); });
		}

		if (const ui::Section section{ "renderdoc-capture", { .title = "Capture" } }; section) {
			if (ui::DrawButtonField({ "renderdoc-trigger", { .label = "Trigger Capture" } }, "Capture", _api && CaptureTargetAvailable()))
				TriggerCapture();
			ui::Text(kPerformanceWarning, { .wrap = true });
			ui::Text("Upscaling and frame generation may be incompatible with captures.", { .wrap = true });

			if (!_api)
				ui::Text("Runtime load failed - install RenderDoc or fix the DLL path, then restart.", { .tone = ui::Tone::kDisabled, .wrap = true });
		}

		if (const ui::Section section{ "renderdoc-captures", { .title = "Captures" } }; section) {
			try {
				if (const ui::Layout row{ "directory-actions", { ui::Fit(), ui::Fit() } }; row) {
					row.Next();
					if (ui::Button({ .label = "Open Capture Directory" }))
						Menu::OpenPath(_resolvedCaptureFolder, DMUI_EXTERNAL_TARGET_DIRECTORY);
					row.Next();
					if (ui::Button({ .label = "Copy Directory Path" }))
						ui::SetClipboardText(_resolvedCaptureFolderUtf8);
				}
				ui::DrawTextField({ "renderdoc-directory", { .label = "Capture Directory" } }, _resolvedCaptureFolderUtf8);
				const auto usageMiB = _captures.DiskUsageBytes() / (1024 * 1024);
				ui::DrawTextField({ "renderdoc-size", { .label = "Capture Size" } }, std::format("{:.2f} GiB", static_cast<double>(usageMiB) / 1024.0));
				if (usageMiB > 0 && ui::DrawButtonField({ "renderdoc-clear", { .label = "Clear All Captures" } }, "Clear"))
					Menu::Get().RequestConfirm("Clear RenderDoc Captures",
						"This permanently deletes every .rdc file in the configured capture directory.", "Clear",
						[this, folder = _resolvedCaptureFolder](std::string_view) -> std::optional<std::string> {
							if (folder != _resolvedCaptureFolder)
								return "The capture directory changed; cancel and request deletion again.";
							_captures.ClearCaptures();
							return std::nullopt;
						});
				DrawCaptureFiles();
			} catch (const std::filesystem::filesystem_error& error) {
				ui::Text(std::format("Capture directory unavailable: {}", error.what()), { .wrap = true });
			}
		}
	}

	void RenderDoc::DrawCaptureFiles()
	{
		std::vector<renderdoc::CaptureFile> files;
		if (const ui::Layout row{ "list-actions", { ui::Fit(), ui::Fit() } }; row) {
			row.Next();
			files = _captures.Inventory(ui::Button({ .label = "Refresh List" }));
			row.Next();
			ui::Text(std::format("({} files)", files.size()), { .tone = ui::Tone::kDisabled });
		}
		if (files.empty()) {
			ui::Text("No capture files found.", { .tone = ui::Tone::kDisabled });
			return;
		}
		const ui::Table table{ "renderdoc-captures",
			{ .sortable = true,
				.columns = { { "Filename" }, { "Size", ui::Fit() }, { .label = "Created", .cell = ui::Fit(), .defaultSort = true, .descending = true }, { "", ui::Fit() } } } };
		if (!table)
			return;
		std::ranges::sort(files, [column = table.SortColumn(), descending = table.SortDescending()](const auto& a, const auto& b) {
			const auto comparison = column == 0u ? a.path.filename().compare(b.path.filename()) :
			                        column == 1u ? (a.bytes > b.bytes) - (a.bytes < b.bytes) :
			                                       (a.modified > b.modified) - (a.modified < b.modified);
			return descending ? comparison > 0 : comparison < 0;
		});
		for (const auto& file : files) {
			const auto filename = util::PathToUtf8(file.path.filename());
			const auto path = util::PathToUtf8(file.path);
			const ui::Id scope{ path };
			table.Next();
			if (ui::Button({ .label = filename, .tooltip = path }))
				Menu::OpenPath(file.path, DMUI_EXTERNAL_TARGET_VIRTUAL_FILE);
			if (!file.deletionError.empty())
				ui::Text(std::format("Deletion failed: {}", file.deletionError), { .wrap = true });
			table.Next();
			const bool megabytes = file.bytes >= 1024 * 1024;
			ui::Text(std::format("{:.1f} {}", static_cast<float>(file.bytes) / (megabytes ? 1024 * 1024 : 1024), megabytes ? "MB" : "KB"));
			table.Next();
			ui::Text(std::format("{:%F %R}", std::chrono::clock_cast<std::chrono::system_clock>(file.modified)));
			table.Next();
			if (ui::Button({ .label = "Delete" })) {
				Menu::Get().RequestConfirm("Delete RenderDoc Capture",
					std::format("This permanently deletes {} ({} MiB).", filename, file.bytes / (1024 * 1024)), "Delete",
					[this, target = file.path](std::string_view) {
						_captures.DeleteCapture(target);
						return std::optional<std::string>{};
					});
			}
		}
	}

	namespace
	{
		cs::AutoRegister<RenderDoc> _autoRegister;
	}
}
