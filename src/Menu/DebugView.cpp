#include "Menu/Menu.h"

#include "Feature.h"
#include "Host/HostClient.h"
#include "Log.h"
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
	bool Menu::ShouldImportImage(
		bool a_hasHandle,
		ImageImportFailure a_previousFailure,
		bool a_sourceChanged,
		bool a_querySucceeded,
		bool a_imageReady,
		bool a_retryDue) noexcept
	{
		return a_sourceChanged ||
		       (a_hasHandle && (!a_querySucceeded || !a_imageReady)) ||
		       (!a_hasHandle &&
				   (a_previousFailure == ImageImportFailure::kNone ||
					   (a_previousFailure == ImageImportFailure::kTransient &&
						   a_retryDue)));
	}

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

		const auto selectedId = _debugViews.SelectedView(a_feature.GetName());
		std::vector<dmui::ChoiceOption<std::string>> options;
		options.reserve(views.size() + 1);
		options.push_back({ {}, "Off", "off" });
		for (const auto& view : views) {
			options.push_back({ std::string(view.id),
				std::string(view.label),
				std::string(view.id) });
		}
		const auto selection = dmui::DrawChoice<std::string>(
			"feature-debug-view",
			std::string(selectedId),
			std::span<const dmui::ChoiceOption<std::string>>{ options },
			"Unavailable",
			"Debug visualization");
		if (selection.changed)
			SetDebugViewSelection(a_feature, *selection.selected);
		DrawDebugTexture(host::HostClient::Get().Client(), a_feature);
	}

	void Menu::DrawDebugTexture(dmui::Client& a_client, const Feature& a_feature)
	{
		const auto views = a_feature.GetDebugViews();
		const auto selectedId = _debugViews.SelectedView(a_feature.GetName());
		const auto selected = std::ranges::find(views, selectedId, &FeatureDebugView::id);
		if (selected == views.end())
			return;
		if (selected->kind == FeatureDebugViewKind::kFullscreen) {
			dmui::ui::TextWrapped(
				"Close the menu to inspect it.");
			return;
		}
		if (!selected->textureProvider)
			return;

		const auto texture = selected->textureProvider(a_feature);
		if (!texture.texture || texture.width == 0 || texture.height == 0) {
			dmui::ui::TextDisabled(
				"%.*s",
				static_cast<int>(texture.unavailableText.size()),
				texture.unavailableText.data());
			_debugImages.erase(std::string(a_feature.GetName()));
			return;
		}
		auto& cached = _debugImages[std::string(a_feature.GetName())];
		const bool generationChanged =
			cached.generation != _debugImageGeneration;
		const bool sourceChanged =
			generationChanged ||
			cached.source != texture.texture ||
			cached.width != texture.width ||
			cached.height != texture.height;
		std::optional<DMUI_ImageInfo> imageInfo;
		bool querySucceeded = true;
		if (cached.image.Handle() && !sourceChanged) {
			if (_hostFrameSerial < cached.retryAfterFrame) {
				dmui::ui::TextDisabled("Preview unavailable. See FO4CommunityShaders.log.");
				return;
			}
			imageInfo = a_client.QueryImage(cached.image.Handle());
			querySucceeded = imageInfo.has_value();
			if (!querySucceeded) {
				const auto result = a_client.LastResult();
				if (cached.loggedFailure.Update(result)) {
					L->warn(
						"Debug image query failed for {}: {}",
						a_feature.GetName(),
						DMUI_ResultToString(result));
				}
			} else {
				cached.loggedFailure.Reset();
			}
		}
		if (ShouldImportImage(
				static_cast<bool>(cached.image.Handle()),
				cached.importFailure,
				sourceChanged,
				querySucceeded,
				imageInfo && imageInfo->status == DMUI_IMAGE_STATUS_READY,
				_hostFrameSerial >= cached.retryAfterFrame)) {
			const auto previousFailure =
				sourceChanged ? log::ChangeLatch<DMUI_Result>{} : cached.loggedFailure;
			cached = {};
			cached.loggedFailure = previousFailure;
			auto imported = a_client.ImportD3D11Image(
				texture.texture, texture.width, texture.height);
			if (!imported) {
				cached.source = texture.texture;
				cached.width = texture.width;
				cached.height = texture.height;
				cached.generation = _debugImageGeneration;
				const auto result = a_client.LastResult();
				cached.importFailure =
					result == DMUI_RESULT_UNSUPPORTED_RESOURCE ||
							result == DMUI_RESULT_INVALID_ARGUMENT ?
						ImageImportFailure::kPermanent :
						ImageImportFailure::kTransient;
				cached.retryAfterFrame = _hostFrameSerial + kImageRetryFrames;
				if (cached.loggedFailure.Update(result)) {
					D3D11_SHADER_RESOURCE_VIEW_DESC descriptor{};
					texture.texture->GetDesc(&descriptor);
					winrt::com_ptr<ID3D11Device> sourceDevice;
					texture.texture->GetDevice(sourceDevice.put());
					// The host rejects views created on another device.
					L->warn(
						"Debug image import failed for {} view {}: {} (result={}, format={}, dimension={}, device={}, renderer={})",
						a_feature.GetName(),
						selectedId,
						DMUI_ResultToString(result),
						result,
						static_cast<unsigned>(descriptor.Format),
						static_cast<unsigned>(descriptor.ViewDimension),
						static_cast<const void*>(sourceDevice.get()),
						static_cast<const void*>(cs::engine::GetDevice()));
				}
				dmui::ui::TextDisabled(
					"Preview unavailable. See FO4CommunityShaders.log.");
				return;
			}
			cached.source = texture.texture;
			cached.width = texture.width;
			cached.height = texture.height;
			cached.generation = _debugImageGeneration;
			cached.image = std::move(*imported);
		}
		if (cached.importFailure != ImageImportFailure::kNone) {
			dmui::ui::TextDisabled(
				"Preview unavailable. See FO4CommunityShaders.log.");
			return;
		}

		const DMUI_ImageDrawOptions options{
			{ (std::max)(1.0f, dmui::ui::GetContentRegionAvail().x), 0.0f },
			{ 0.0f, 0.0f },
			{ 1.0f, 1.0f },
			{ 1.0f, 1.0f, 1.0f, 1.0f },
			1u,
			0u
		};
		if (!dmui::ui::Image(cached.image.Handle(), options)) {
			L->warn(
				"Debug image draw failed for {}: {}",
				a_feature.GetName(),
				DMUI_ResultToString(dmui::ui::LastResult()));
		}
	}
}
