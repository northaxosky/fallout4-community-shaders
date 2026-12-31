#include "Menu/Menu.h"

#include "Host/HostClient.h"
#include "Log.h"
#include "Render/FrameDispatcher.h"
#include "Render/ShaderCacheClear.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/CSUtil.h"
#include "Utils/PathUtf8.h"

#include <format>
#include <utility>

namespace
{
	auto* L = cs::log::Get("cs.menu");
}
namespace cs
{
	void Menu::StartupLoadSnapshot::Capture(const toml::table& a_root)
	{
		_loads.clear();
		if (const auto* features = a_root["features"].as_table()) {
			for (const auto& [key, node] : *features) {
				if (const auto* feature = node.as_table())
					_loads.emplace(std::string(key.str()), feature_config::ParseActivation(key.str(), *feature));
			}
		}
	}

	bool Menu::StartupLoadSnapshot::RequiresRestart(
		std::string_view a_key, bool a_requested) const
	{
		const auto found = _loads.find(std::string(a_key));
		const bool atStartup = found != _loads.end() && found->second;
		return a_requested != atStartup;
	}

	Menu::Menu()
	{
		// The client must outlive the menu's owned dialog session.
		(void)host::HostClient::Get();
	}

	Menu& Menu::Get()
	{
		static Menu instance;
		return instance;
	}

	void Menu::Load()
	{
		_debugViews.Clear();
		const auto root = feature_config::GetRoot();
		_startupLoads.Capture(root);
		const auto* menu = root["menu"].as_table();
		if (!menu)
			return;

		const auto selection = settings::ParseCoreSection(settings::core::kMenu, root, "menu");
		_wumbo = selection.wumbo;
		if (const auto* previews = (*menu)["debug_view_previews"].as_table()) {
			for (const auto& [feature, node] : *previews) {
				if (const auto view = node.value<std::string>()) {
					_debugViews.Select(
						std::string(feature.str()),
						*view,
						FeatureDebugViewKind::kTexturePreview);
				} else {
					L->warn("menu.debug_view_previews.{} must be a string", feature.str());
				}
			}
		}
		if (!selection.debugViewFeature.empty() && !selection.debugView.empty()) {
			_debugViews.Select(
				std::move(selection.debugViewFeature),
				std::move(selection.debugView),
				FeatureDebugViewKind::kFullscreen);
		}
	}

	bool Menu::Save()
	{
		const auto& fullscreen = _debugViews.Fullscreen();
		auto menu = settings::SerializeFull(settings::core::kMenu, settings::core::Menu{
																	   .debugViewFeature = fullscreen.feature,
																	   .debugView = fullscreen.view,
																	   .wumbo = _wumbo });
		toml::table previews;
		for (const auto& [feature, view] : _debugViews.Previews())
			previews.insert_or_assign(feature, view);
		menu.insert_or_assign("debug_view_previews", std::move(previews));

		const auto result = feature_config::UpdateTopLevelSection("menu", menu);
		if (!result) {
			L->warn("Failed to save menu configuration: {}", result.error);
			return false;
		}
		return true;
	}

	void Menu::ObserveHostFrame()
	{
		++_hostFrameSerial;
		_dialog.Poll();
		const auto request = std::exchange(_confirmRequest, std::nullopt);
		if (!request)
			return;
		if (_dialog.Active())
			ShowToast("Finish the current dialog before deleting files.", 4.0f);
		else
			StartDialog({ .title = request->title, .body = request->body, .acceptLabel = request->accept, .cancelLabel = "Cancel" }, request->submit);
	}

	void Menu::OnHostDeviceReady() noexcept
	{
		++_debugImageGeneration;
		ReleaseImages();
	}

	void Menu::StartDialog(const dmui::DialogInfo& a_info, dmui::DialogSession::Submit a_submit)
	{
		const auto opened = _dialog.Open(host::HostClient::Get().Client(), a_info, [submit = std::move(a_submit)](std::string_view a_text) -> std::optional<std::string> {
			try {
				return submit(a_text);
			} catch (...) {
				return std::format("Operation failed: {}", util::CurrentExceptionMessage());
			}
		});
		if (!opened)
			L->warn("Dialog request failed: {}", opened.Name());
	}

	void Menu::ClearShaderCache()
	{
		const auto cleared = engine::ClearShaderCache(engine::ShaderCacheScope::kMemoryAndDisk);
		if (!cleared.succeeded) {
			L->warn("Failed to clear shader cache at '{}': {}", util::PathToUtf8(cleared.root), cleared.error);
			ShowToast(
				"Failed to clear the shader cache (see log)",
				4.0f,
				dmui::Severity::kError);
			return;
		}
		L->info("Cleared {} shader cache entries from '{}'", cleared.removed, util::PathToUtf8(cleared.root));
		ShowToast("Shader cache cleared", 2.5f);
	}

	void Menu::RequestConfirm(std::string a_title, std::string a_body, std::string a_accept, dmui::DialogSession::Submit a_submit)
	{
		_confirmRequest = { std::move(a_title), std::move(a_body), std::move(a_accept), std::move(a_submit) };
	}

	void Menu::RequestClearShaderCache()
	{
		RequestConfirm("Clear Shader Cache",
			"This deletes every compiled shader record on disk. Shaders are recompiled the next time they are needed.",
			"Clear", [](std::string_view) -> std::optional<std::string> {
				render::PostToFrame(&ClearShaderCache);
				return std::nullopt;
			});
	}

	void Menu::ReleaseImages() noexcept
	{
		_debugImages.clear();
		_presetGallery.Release();
	}

	void Menu::OpenPath(const std::filesystem::path& a_path, DMUI_ExternalTargetKind a_kind)
	{
		std::error_code error;
		const auto absolute = std::filesystem::absolute(a_path, error);
		const auto target = util::PathToUtf8(error ? a_path : absolute);
		std::uint32_t nativeError{};
		const auto opened = host::HostClient::Get().Client().OpenExternal({ .kind = a_kind, .target = target }, &nativeError);
		if (opened)
			return;
		L->warn("Cannot open '{}' or its folder: {} (native error {})", target, opened.Name(), nativeError);
		ShowToast(std::format("Could not open the location: {}. See log.", opened.Name()), 4.0f, dmui::Severity::kError);
	}

	void Menu::ShowToast(
		std::string a_text,
		float a_seconds,
		dmui::Severity a_severity,
		std::string a_title)
	{
		host::HostClient::Get().PostNotification(
			a_severity,
			std::move(a_text),
			a_seconds,
			std::move(a_title));
	}
}
