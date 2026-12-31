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

		constexpr float kPictureHeight = 7.0f;
		constexpr std::size_t kPicturesPerRow = 4;
	}

	void PresetGallery::Release() noexcept
	{
		_identity.clear();
		_opened = nullptr;
		for (auto& pictures : _pictures)
			pictures.clear();
	}

	void PresetGallery::Load(Picture& a_picture)
	{
		if (a_picture.failed)
			return;
		if (!a_picture.image)
			a_picture.image = host::HostClient::Get().Client().CreateImageFromFile(util::PathToUtf8(a_picture.file));
		const auto info = a_picture.image.Info();
		const bool ready = info.status == DMUI_IMAGE_STATUS_READY;
		a_picture.size = ready ? ui::Vec2{ static_cast<float>(info.contentWidth), static_cast<float>(info.contentHeight) } : ui::Vec2{};
		// The host takes a few files at a time; ask again next frame.
		if (info.status != DMUI_IMAGE_STATUS_FAILED || info.failure == DMUI_RESULT_BUSY)
			return;
		L->warn("Could not show the picture {}: {}", util::PathToUtf8(a_picture.file), DMUI_ResultToString(info.failure));
		a_picture.failed = true;
		a_picture.image = {};
	}

	std::optional<std::size_t> PresetGallery::DrawPictures(const char* a_id, std::vector<const Picture*> a_pictures, const char* a_tooltip)
	{
		std::optional<std::size_t> clicked;
		if (a_pictures.empty())
			return clicked;
		const std::vector<ui::Column> columns(kPicturesPerRow);
		const ui::Table table{ a_id, { .noHeader = true, .columns = columns } };
		if (!table)
			return clicked;
		for (std::size_t i = 0; i < a_pictures.size(); ++i) {
			table.Next();
			const auto& picture = *a_pictures[i];
			// An image takes no clicks, so it is drawn on a canvas.
			const auto area = ui::Canvas(std::to_string(i), { .heightUnits = kPictureHeight });
			const float scale = std::min(area.Width() / picture.size.x, area.Height() / picture.size.y);
			ui::Draw([&](ui::Shapes& a_shapes) { a_shapes.Image(picture.image, area.min, { area.min.x + picture.size.x * scale, area.min.y + picture.size.y * scale }); });
			if (!a_tooltip)
				continue;
			ui::TooltipText(a_tooltip);
			if (area.pressed)
				clicked = i;
		}
		return clicked;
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

		std::array<std::vector<const Picture*>, kPictureKinds> shown;
		for (std::size_t kind = 0; kind < _pictures.size(); ++kind) {
			for (auto& picture : _pictures[kind]) {
				Load(picture);
				if (picture.size.x > 0.0f && picture.size.y > 0.0f)
					shown[kind == kScreenshots ? kScreenshots : 0].push_back(&picture);
			}
		}
		DrawPictures("preset-pictures", shown[0]);
		if (const auto clicked = DrawPictures("preset-screenshots", shown[kScreenshots], "Click to show it large or to close it.")) {
			const auto* picture = shown[kScreenshots][*clicked];
			_opened = _opened == picture ? nullptr : picture;
		}
		if (_opened)
			static_cast<void>(ui::Image(_opened->image));
	}

	void Menu::DrawPresetPictureChoices(PresetExport& a_form)
	{
		// Without a choice, a replaced preset keeps the pictures it has.
		const auto* replaced = PresetManager::Get().Find(MakePresetIdentity(false, a_form.name));
		const auto kept = replaced ? FindPictures(replaced->path, replaced->manifest) : PictureFiles{};
		for (std::size_t kind = 0; kind < kPictureSlots.size(); ++kind) {
			const auto& slot = kPictureSlots[kind];
			const auto& files = a_form.pictures[kind] ? *a_form.pictures[kind] : kept[kind];
			ui::DrawActionField({ std::format("preset-export-{}", slot.key), { .label = slot.label, .help = "Shown on the Presets page." } }, [&] {
				const ui::Layout row{ "picture", { ui::Fill(), ui::Fit(), ui::Fit() } };
				if (!row)
					return;
				row.Next();
				ui::Text(files.size() > 1 ? std::format("{} pictures", files.size()) : files.empty() ? "None" :
																									   util::PathToUtf8(files.front().filename()));
				row.Next();
				if (ui::Button({ .label = "Browse", .enabled = !util::IsFileDialogOpen() })) {
					std::wstring pattern;
					for (const auto extension : kPictureExtensions)
						pattern += (pattern.empty() ? L"*" : L";*") + util::PathFromUtf8(extension).native();
					util::PickFiles({ .owner = engine::GetGameWindow(), .title = L"Pick " + util::PathFromUtf8(slot.label).native(), .typeName = L"Pictures", .pattern = std::move(pattern), .several = slot.several },
						[kind](std::vector<std::filesystem::path> a_files) {
							if (auto& form = Menu::Get()._presetExport)
								form->pictures[kind] = std::move(a_files);
						});
				}
				row.Next();
				if (ui::Button({ .label = "Clear", .enabled = !files.empty() }))
					a_form.pictures[kind].emplace();
			});
		}
	}
}
