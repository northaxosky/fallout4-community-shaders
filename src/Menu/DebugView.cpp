#include "Menu/Menu.h"

#include "Feature.h"
#include "Host/HostClient.h"
#include "Log.h"
#include "Menu/SettingWidgets.h"
#include "Render/Engine.h"
#include "Render/FrameDispatcher.h"

#include <algorithm>
#include <span>
#include <string>
#include <vector>

#include <d3d11.h>
#include <winrt/base.h>
namespace
{
	auto* L = cs::log::Get("cs.menu");

	constexpr std::uint64_t kImageRetryFrames = 60;

	const cs::FeatureDebugView* ResolveDebugView(
		std::string_view a_feature,
		std::string_view a_view)
	{
		for (const auto* feature : cs::FeatureManager::Get().GetAll()) {
			if (!feature || feature->GetName() != a_feature)
				continue;
			const auto views = feature->GetDebugViews();
			const auto found = std::ranges::find(views, a_view, &cs::FeatureDebugView::id);
			return found == views.end() ? nullptr : &*found;
		}
		return nullptr;
	}
}

namespace cs
{
	void Menu::ApplyDebugViewSelections()
	{
		debug_view::SelectionState valid;
		const auto& fullscreen = _debugViews.Fullscreen();
		if (!fullscreen.Empty()) {
			const auto* view = ResolveDebugView(fullscreen.feature, fullscreen.view);
			if (view && view->kind == FeatureDebugViewKind::kFullscreen) {
				valid.Select(
					fullscreen.feature,
					fullscreen.view,
					FeatureDebugViewKind::kFullscreen);
			}
		}
		for (const auto& [feature, viewId] : _debugViews.Previews()) {
			const auto* view = ResolveDebugView(feature, viewId);
			if (view && view->kind == FeatureDebugViewKind::kTexturePreview)
				valid.Select(feature, viewId, FeatureDebugViewKind::kTexturePreview);
		}

		_debugViews = std::move(valid);
		render::PostToFrame([this] {
			std::vector<FeatureDebugSelection> selections;
			if (!_debugViews.Fullscreen().Empty()) {
				selections.push_back({ .feature = _debugViews.Fullscreen().feature,
					.view = _debugViews.Fullscreen().view });
			}
			for (const auto& [feature, view] : _debugViews.Previews())
				selections.push_back({ .feature = feature, .view = view });
			if (FeatureManager::Get().ApplyDebugViews(selections))
				return;
			L->warn("Invalid debug-view state; disabling debug views");
			_debugViews.Clear();
			FeatureManager::Get().ApplyDebugViews({});
		});
	}

	void Menu::SetDebugViewSelection(const Feature& a_feature, std::string_view a_view)
	{
		SelectDebugView(a_feature, a_view);
		(void)Save();
	}

	void Menu::SelectDebugView(const Feature& a_feature, std::string_view a_view)
	{
		_debugImages.erase(std::string(a_feature.GetName()));
		if (a_view.empty()) {
			_debugViews.ClearFeature(a_feature.GetName());
		} else {
			const auto views = a_feature.GetDebugViews();
			const auto selected = std::ranges::find(views, a_view, &FeatureDebugView::id);
			if (selected == views.end())
				return;
			_debugViews.Select(
				std::string(a_feature.GetName()),
				std::string(a_view),
				selected->kind);
		}
		ApplyDebugViewSelections();
	}

	void Menu::DrawDebugViewSelector(const Feature& a_feature)
	{
		const auto views = a_feature.GetDebugViews();
		if (views.empty())
			return;

		std::string selected(_debugViews.SelectedView(a_feature.GetName()));
		std::vector<ui::Option<std::string>> options{ { {}, "Off" } };
		for (const auto& view : views)
			options.push_back({ std::string(view.id), std::string(view.label) });
		if (ui::PickChoice<std::string>({ "feature-debug-view", { .label = "Debug visualization" } }, selected, options))
			SetDebugViewSelection(a_feature, selected);
		DrawDebugTexture(a_feature);
	}

	void Menu::DrawDebugTexture(const Feature& a_feature)
	{
		const auto views = a_feature.GetDebugViews();
		const auto selectedId = _debugViews.SelectedView(a_feature.GetName());
		const auto selected = std::ranges::find(views, selectedId, &FeatureDebugView::id);
		if (selected == views.end())
			return;
		if (selected->kind == FeatureDebugViewKind::kFullscreen) {
			ui::Text("Close the menu to inspect it.", { .wrap = true });
			return;
		}
		if (!selected->textureProvider)
			return;

		const auto texture = selected->textureProvider(a_feature);
		const std::string name(a_feature.GetName());
		if (!texture.texture || texture.width == 0 || texture.height == 0) {
			ui::Text(texture.unavailableText, { .tone = ui::Tone::kDisabled });
			_debugImages.erase(name);
			return;
		}
		auto& cached = _debugImages[name];
		const DebugImage::Source source{ texture.texture, texture.width, texture.height, _debugImageGeneration };
		const bool lost = cached.image.Info().status != DMUI_IMAGE_STATUS_READY && _hostFrameSerial >= cached.retryAfterFrame;
		if (cached.source != source || lost) {
			cached.source = source;
			cached.image = host::HostClient::Get().Client().CreateImageFromD3D11(texture.texture, texture.width, texture.height);
			cached.retryAfterFrame = _hostFrameSerial + kImageRetryFrames;
			LogImageFailure(name, selectedId, cached);
		}
		if (!cached.image || !ui::Image(cached.image))
			ui::Text("Preview unavailable. See FO4CommunityShaders.log.", { .tone = ui::Tone::kDisabled });
	}

	void Menu::LogImageFailure(std::string_view a_feature, std::string_view a_view, DebugImage& a_image)
	{
		if (a_image.image) {
			a_image.loggedFailure.Reset();
			return;
		}
		const dmui::Result failure = a_image.image.Info().failure;
		if (!a_image.loggedFailure.Update(failure.code))
			return;
		D3D11_SHADER_RESOURCE_VIEW_DESC descriptor{};
		a_image.source.view->GetDesc(&descriptor);
		winrt::com_ptr<ID3D11Device> device;
		a_image.source.view->GetDevice(device.put());
		// The host rejects views created on another device.
		L->warn("Debug image import failed for {} view {}: {} (format={}, dimension={}, device={}, renderer={})",
			a_feature, a_view, failure.Name(), static_cast<unsigned>(descriptor.Format), static_cast<unsigned>(descriptor.ViewDimension),
			static_cast<const void*>(device.get()), static_cast<const void*>(engine::GetDevice()));
	}
}
