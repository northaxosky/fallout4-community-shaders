#include "Menu/PresetGallery.h"

#include "Host/HostClient.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "Render/Engine.h"
#include "Utils/FileDialog.h"
#include "Utils/PathUtf8.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cs
{
	namespace
	{
		auto* L = log::Get("cs.presets");

		// Heights in frame heights.
		constexpr std::array<float, kPictureKinds> kHeights{ 6.0f, 6.0f, 5.0f };

		dmui::ui::Vec2 Fit(dmui::ui::Vec2 a_picture, float a_width, float a_height)
		{
			const float scale = std::min(a_width / a_picture.x, a_height / a_picture.y);
			return { a_picture.x * scale, a_picture.y * scale };
		}
	}

	void PresetGallery::Release() noexcept
	{
		_identity.clear();
		_opened.reset();
		for (auto& pictures : _pictures)
			pictures.clear();
	}

	void PresetGallery::Load(Picture& a_picture)
	{
		if (a_picture.failed)
			return;
		auto& client = host::HostClient::Get().Client();
		auto failure = DMUI_RESULT_OK;
		if (!a_picture.image.Handle()) {
			if (auto image = client.LoadImageFile(util::PathToUtf8(a_picture.file).c_str()))
				a_picture.image = std::move(*image);
			else
				failure = client.LastResult();
			// The host takes a few files at a time; ask again next frame.
			if (failure == DMUI_RESULT_OK || failure == DMUI_RESULT_BUSY)
				return;
		} else {
			const auto info = client.QueryImage(a_picture.image.Handle());
			const bool ready = info && info->status == DMUI_IMAGE_STATUS_READY;
			a_picture.size = ready ? dmui::ui::Vec2{ static_cast<float>(info->contentWidth), static_cast<float>(info->contentHeight) } : dmui::ui::Vec2{};
			if (info && info->status != DMUI_IMAGE_STATUS_FAILED)
				return;
			failure = info ? info->failure : client.LastResult();
		}
		L->warn("Could not show the picture {}: {}", util::PathToUtf8(a_picture.file), DMUI_ResultToString(failure));
		a_picture.failed = true;
		a_picture.image = {};
	}

	bool PresetGallery::DrawPicture(const Picture& a_picture, dmui::ui::Vec2 a_size, const std::string& a_id)
	{
		bool pressed = false;
		if (!a_id.empty()) {
			// The library's pictures take no clicks, so one covers a selectable.
			const auto corner = dmui::ui::GetCursorScreenPos();
			pressed = dmui::ui::Selectable(a_id.c_str(), false, dmui::ui::SelectableFlags::kNone, a_size);
			dmui::ui::SetCursorScreenPos(corner);
		}
		static_cast<void>(dmui::ui::Image(a_picture.image.Handle(), a_size));
		return pressed;
	}

	void PresetGallery::Draw(const Preset& a_preset, std::uint32_t a_revision)
	{
		if (_identity != a_preset.identity || _revision != a_revision) {
			Release();
			_identity = a_preset.identity;
			_revision = a_revision;
			const auto files = FindPictures(a_preset.path, a_preset.manifest);
			for (std::size_t kind = 0; kind < files.size(); ++kind) {
				for (const auto& file : files[kind])
					_pictures[kind].push_back({ .file = file });
			}
		}

		const float width = std::max(1.0f, dmui::ui::GetContentRegionAvail().x);
		const float line = dmui::ui::GetFrameHeight();
		const float gap = line * 0.5f;
		float left = 0.0f;
		for (std::size_t kind = 0; kind < _pictures.size(); ++kind) {
			// The screenshots start a row of their own.
			if (kind == kScreenshots)
				left = 0.0f;
			for (std::size_t i = 0; i < _pictures[kind].size(); ++i) {
				auto& picture = _pictures[kind][i];
				Load(picture);
				if (picture.size.x <= 0.0f || picture.size.y <= 0.0f)
					continue;
				const auto size = Fit(picture.size, width, line * kHeights[kind]);
				if (left >= size.x + gap) {
					dmui::ui::SameLine(0.0f, gap);
					left -= size.x + gap;
				} else {
					left = width - size.x;
				}
				if (DrawPicture(picture, size, kind == kScreenshots ? std::format("##screenshot{}", i) : std::string{}))
					_opened = _opened == i ? std::nullopt : std::optional{ i };
				if (kind == kScreenshots)
					ui::Tooltip("Click to show it large or to close it.");
			}
		}
		if (!_opened)
			return;
		const auto& picture = _pictures[kScreenshots][*_opened];
		if (picture.size.x > 0.0f && DrawPicture(picture, Fit(picture.size, width, picture.size.y * width / picture.size.x), "##screenshot-large"))
			_opened.reset();
	}

	void Menu::DrawPresetPictureChoices(PresetExport& a_form)
	{
		// Without a choice, a replaced preset keeps the pictures it has.
		const auto* replaced = PresetManager::Get().Find(MakePresetIdentity(false, a_form.name));
		const auto kept = replaced ? FindPictures(replaced->path, replaced->manifest) : PictureFiles{};
		for (std::size_t kind = 0; kind < kPictureSlots.size(); ++kind) {
			const auto& slot = kPictureSlots[kind];
			const auto& files = a_form.pictures[kind] ? *a_form.pictures[kind] : kept[kind];
			ui::DrawActionField({ std::format("preset-export-{}", slot.key), { .label = slot.label, .help = "Shown on the Presets page." } }, [&](const char* a_hidden) {
				const auto shown = files.size() > 1 ? std::format("{} pictures", files.size()) : files.empty() ? "None" :
				                                                                                                 util::PathToUtf8(files.front().filename());
				dmui::ui::Text("%s", shown.c_str());
				dmui::ui::SameLine();
				{
					const dmui::DisabledScope disabled{ util::IsFileDialogOpen() };
					if (dmui::ui::Button((std::string("Browse") + a_hidden).c_str())) {
						std::wstring pattern;
						for (const auto extension : kPictureExtensions)
							pattern += (pattern.empty() ? L"*" : L";*") + util::PathFromUtf8(extension).native();
						util::PickFiles({ .owner = engine::GetGameWindow(), .title = L"Pick " + util::PathFromUtf8(slot.label).native(), .typeName = L"Pictures", .pattern = std::move(pattern), .several = slot.several },
							[kind](std::vector<std::filesystem::path> a_files) {
								if (auto& form = Menu::Get()._presetExport)
									form->pictures[kind] = std::move(a_files);
							});
					}
				}
				dmui::ui::SameLine();
				const dmui::DisabledScope disabled{ files.empty() };
				if (dmui::ui::Button((std::string("Clear") + a_hidden).c_str()))
					a_form.pictures[kind].emplace();
				return ui::EditResult{};
			});
		}
	}
}
