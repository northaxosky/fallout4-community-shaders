#include "Menu/Menu.h"

#include "Host/HostClient.h"
#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsLayout.h"
#include "Render/ShaderCacheClear.h"
#include "RenderDoc.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/CSUtil.h"

#include <format>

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
					_loads.emplace(std::string(key.str()), (*feature)["load"].value_or(false));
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

		settings::core::Menu selection;
		if (std::string error; !settings::ParseTable(settings::core::kMenu, *menu, selection, error))
			L->warn("menu.{}; ignoring the fullscreen debug view", error);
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
																	   .debugView = fullscreen.view });
		toml::table previews;
		for (const auto& [feature, view] : _debugViews.Previews())
			previews.insert_or_assign(feature, view);
		menu.insert_or_assign("debug_view_previews", std::move(previews));

		const auto result = feature_config::UpdateTopLevelSection("menu", menu);
		if (!result) {
			L->warn("Failed to save debug-view configuration: {}", result.error);
			return false;
		}
		return true;
	}

	void Menu::ObserveHostFrame(dmui::Client& a_client)
	{
		++_hostFrameSerial;
		const bool active = _dialog.Active();
		_dialog.Poll();
		if (active && _dialog.LastResult() != DMUI_RESULT_OK)
			L->warn("Dialog polling failed: {}", DMUI_ResultToString(_dialog.LastResult()));
		const auto operation = _clearRequested.exchange(ClearRequest::kNone, std::memory_order_acq_rel);
		if (operation == ClearRequest::kNone)
			return;
		if (_dialog.Active()) {
			ShowToast("Finish the current dialog before deleting files.", 4.0);
			return;
		}
		const bool captures = operation == ClearRequest::kClearRenderDocCaptures;
		const DMUI_DialogDescriptor descriptor{
			DMUI_DIALOG_KIND_CONFIRM,
			captures ? "Clear RenderDoc Captures" : "Clear Shader Cache",
			captures ? "This permanently deletes every .rdc file in the configured capture directory." :
					   "This deletes every compiled shader record on disk. Shaders are recompiled the next time they are needed.",
			"Clear",
			"Cancel",
			nullptr,
			nullptr,
			1u
		};
		if (captures) {
			const auto path = features::RenderDoc::GetSingleton()->CaptureDirectory();
			StartDialog(a_client, descriptor, [path](std::string_view) -> std::optional<std::string> {
				auto* renderDoc = features::RenderDoc::GetSingleton();
				if (path != renderDoc->CaptureDirectory())
					return "The capture directory changed; cancel and request deletion again.";
				renderDoc->ClearCaptures();
				return std::nullopt;
			});
		} else {
			StartDialog(a_client, descriptor, [this](std::string_view) -> std::optional<std::string> {
				std::string error;
				if (!ClearShaderCache(error))
					return error;
				return std::nullopt;
			});
		}
	}

	void Menu::OnHostDeviceReady() noexcept
	{
		++_debugImageGeneration;
		ReleaseDebugImages();
	}

	void Menu::StartDialog(
		dmui::Client& a_client,
		const DMUI_DialogDescriptor& a_descriptor,
		dmui::DialogSession::Submit a_submit)
	{
		if (!_dialog.Open(a_client, a_descriptor, [submit = std::move(a_submit)](std::string_view a_text) -> std::optional<std::string> {
				try {
					return submit(a_text);
				} catch (...) {
					return std::format("Operation failed: {}", util::CurrentExceptionMessage());
				}
			})) {
			L->warn(
				"Dialog request failed: {}",
				DMUI_ResultToString(_dialog.LastResult()));
		}
	}

	bool Menu::ClearShaderCache(std::string& a_error)
	{
		const auto cleared = engine::ClearShaderCache(engine::ShaderCacheScope::kMemoryAndDisk);
		if (!cleared.succeeded) {
			L->warn("Failed to clear shader cache at '{}': {}", cleared.root.string(), cleared.error);
			ShowToast(
				"Failed to clear the shader cache (see log)",
				4.0,
				DMUI_STATUS_SEVERITY_ERROR);
			a_error = "Failed to clear the shader cache; see the log.";
			return false;
		}
		L->info("Cleared {} shader cache entries from '{}'", cleared.removed, cleared.root.string());
		ShowToast("Shader cache cleared", 2.5);
		return true;
	}

	void Menu::RequestClearShaderCache() noexcept
	{
		_clearRequested.store(ClearRequest::kClearCache, std::memory_order_release);
	}

	void Menu::RequestClearRenderDocCaptures() noexcept
	{
		_clearRequested.store(ClearRequest::kClearRenderDocCaptures, std::memory_order_release);
	}

	bool Menu::DrawRestartRequired(dmui::Client& a_client, std::string_view a_operation)
	{
		return CheckHostResult(
			a_client,
			dmui::DrawStyledText(
				a_client,
				"Restart required",
				{ .tone = dmui::TextTone::kStatusWarning }),
			a_operation);
	}

	bool Menu::DrawSectionTable(
		dmui::Client& a_client,
		const ui::SectionTable& a_table,
		const std::function<bool()>& a_draw)
	{
		const ui::Section section{ a_table.id, a_table.title };
		if (!section)
			return true;
		if (a_table.note)
			dmui::ui::TextWrapped("%s", a_table.note);
		return CheckHostResult(a_client, ui::DrawTable(a_client, a_table.tableId, a_draw), a_table.operation);
	}

	bool Menu::CheckHostResult(
		dmui::Client& a_client,
		bool a_succeeded,
		std::string_view a_operation)
	{
		std::string operation(a_operation);
		if (a_succeeded) {
			_hostCallFailures.erase(operation);
			return true;
		}

		const auto result = a_client.LastResult();
		if (_hostCallFailures[std::move(operation)].Update(result))
			L->warn("DearModdingUI {} failed: {}", a_operation, DMUI_ResultToString(result));
		return false;
	}

	void Menu::ReleaseDebugImages() noexcept
	{
		_debugImages.clear();
	}

	void Menu::ShowToast(
		std::string a_text,
		double a_durationSec,
		DMUI_StatusSeverity a_severity,
		std::string a_title)
	{
		host::HostClient::Get().PostNotification(
			a_severity,
			std::move(a_text),
			static_cast<std::uint32_t>(a_durationSec * 1000.0),
			std::move(a_title));
	}
}
