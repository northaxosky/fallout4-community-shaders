#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cs::ui
{
	namespace
	{
		constexpr std::string_view kPaletteKey = "color_palette";
		constexpr std::size_t kPaletteSize = 16;
		constexpr std::size_t kSwatchesPerRow = 8;

		struct PaletteSettings
		{
			settings::StringList favorites;
		};

		constexpr settings::Schema kPaletteSchema{
			std::tuple{ settings::StringListField{ "favorites", "Favorite colors in every color popup, as #RRGGBB; the first 16 show.", &PaletteSettings::favorites } }
		};

		// UI thread only.
		struct Palette
		{
			std::vector<util::Rgb> favorites;
			std::vector<util::Rgb> recents;
			// The open popup already holds the newest recent color.
			bool tracked = false;
			bool removing = false;
			// The control whose popup holds an edit that is not finished.
			std::string editing;

			static Palette& Get()
			{
				static Palette palette;
				return palette;
			}

			// One popup adds one recent color, however many edits it takes.
			void Track(const util::Rgb& a_color)
			{
				if (std::exchange(tracked, true))
					recents.erase(recents.begin());
				std::erase(recents, a_color);
				recents.insert(recents.begin(), a_color);
				if (recents.size() > kPaletteSize)
					recents.pop_back();
			}

			void Save() const
			{
				PaletteSettings values;
				for (const auto& color : favorites)
					values.favorites.push_back(util::FormatHexColor(color));
				const std::array path{ std::string_view("menu"), kPaletteKey };
				if (const auto saved = feature_config::UpdateOwnedSettings(path, settings::SerializeFull(kPaletteSchema, values)); !saved)
					cs::Menu::ShowToast(saved.error, 6.0, DMUI_STATUS_SEVERITY_ERROR);
			}

		private:
			Palette()
			{
				const auto root = feature_config::GetRoot();
				const auto* menu = root["menu"].as_table();
				if (!menu)
					return;
				for (const auto& text : settings::ParseCoreSection(kPaletteSchema, *menu, kPaletteKey).favorites) {
					if (const auto color = util::ParseHexColor(text); color && favorites.size() < kPaletteSize)
						favorites.push_back(*color);
				}
			}
		};

		bool DrawSwatch(const char* a_id, const util::Rgb& a_color, dmui::ui::Vec2 a_size)
		{
			using dmui::ui::Color;
			const dmui::ui::Vec4 color{ a_color[0] / 255.0f, a_color[1] / 255.0f, a_color[2] / 255.0f, 1.0f };
			dmui::ui::PushStyleColor(Color::kButton, color);
			dmui::ui::PushStyleColor(Color::kButtonHovered, color);
			dmui::ui::PushStyleColor(Color::kButtonActive, color);
			// The border keeps a color near the background visible.
			dmui::ui::PushStyleVar(dmui::ui::StyleVar::kFrameBorderSize, 1.0f);
			const bool pressed = dmui::ui::Button(a_id, a_size);
			dmui::ui::PopStyleVar();
			dmui::ui::PopStyleColor(3);
			Tooltip([&] { return util::FormatHexColor(a_color); });
			return pressed;
		}

		// The index of the swatch pressed this frame, if any.
		std::optional<std::size_t> DrawSwatches(const char* a_id, const std::vector<util::Rgb>& a_colors)
		{
			std::optional<std::size_t> pressed;
			const float side = dmui::ui::GetFrameHeight();
			dmui::ui::PushID(a_id);
			for (std::size_t i = 0; i < a_colors.size(); ++i) {
				if (i % kSwatchesPerRow != 0)
					dmui::ui::SameLine();
				if (DrawSwatch(("##" + std::to_string(i)).c_str(), a_colors[i], { side, side }))
					pressed = i;
			}
			dmui::ui::PopID();
			return pressed;
		}

		EditResult EditChannels(util::Rgb& a_rgb)
		{
			EditResult result;
			constexpr const char* channels[]{ "R", "G", "B" };
			constexpr std::uint8_t minimum = 0, maximum = 255;
			for (std::size_t i = 0; i < a_rgb.size(); ++i) {
				result.changed |= dmui::ui::SliderScalar(channels[i], &a_rgb[i], &minimum, &maximum);
				result.completed |= dmui::ui::IsItemDeactivatedAfterEdit();
			}
			auto text = util::FormatHexColor(a_rgb);
			char buffer[16]{};
			text.copy(buffer, sizeof(buffer) - 1);
			if (dmui::ui::InputText("Hex", buffer, sizeof(buffer))) {
				if (const auto typed = util::ParseHexColor(buffer); typed && *typed != a_rgb) {
					a_rgb = *typed;
					result.changed = true;
				}
			}
			result.completed |= dmui::ui::IsItemDeactivatedAfterEdit();
			return result;
		}

		// The palette color picked this frame, if any.
		std::optional<util::Rgb> DrawPalette(const util::Rgb& a_rgb)
		{
			auto& palette = Palette::Get();
			auto& favorites = palette.favorites;
			std::optional<util::Rgb> picked;

			dmui::ui::Text("Favorites");
			if (const auto index = DrawSwatches("favorites", favorites)) {
				if (palette.removing) {
					favorites.erase(favorites.begin() + static_cast<std::ptrdiff_t>(*index));
					palette.Save();
				} else {
					picked = favorites[*index];
				}
			}
			{
				const dmui::DisabledScope disabled{ favorites.size() >= kPaletteSize || std::ranges::contains(favorites, a_rgb) };
				if (dmui::ui::Button("Save")) {
					favorites.push_back(a_rgb);
					palette.Save();
				}
			}
			Tooltip("Adds this color to the favorites, up to %u", static_cast<unsigned>(kPaletteSize));
			dmui::ui::SameLine();
			static_cast<void>(dmui::ui::Checkbox("Remove", &palette.removing));
			Tooltip("While on, a click on a favorite removes it");

			if (!palette.recents.empty()) {
				dmui::ui::Text("Recent");
				if (const auto index = DrawSwatches("recent", palette.recents))
					picked = palette.recents[*index];
			}
			return picked;
		}
	}

	settings::Section ColorPaletteSection()
	{
		return { { "menu", std::string(kPaletteKey) }, settings::MakeSchemaView(kPaletteSchema) };
	}

	EditResult EditColor(const char* a_id, util::Rgb& a_rgb)
	{
		EditResult result;
		auto& palette = Palette::Get();
		dmui::ui::PushID(a_id);
		if (DrawSwatch("##color", a_rgb, { -1.0f, 0.0f })) {
			palette.tracked = palette.removing = false;
			dmui::ui::OpenPopup("popup");
		}
		if (const dmui::ui::PopupScope popup{ "popup" }; popup) {
			result = EditChannels(a_rgb);
			if (result.completed)
				palette.Track(a_rgb);
			if (const auto picked = DrawPalette(a_rgb); picked && *picked != a_rgb) {
				a_rgb = *picked;
				result.changed = result.completed = true;
			}
			if (result.completed)
				palette.editing.clear();
			else if (result.changed)
				palette.editing = a_id;
		} else if (palette.editing == a_id) {
			// A click outside closes the popup before its control can report.
			palette.editing.clear();
			palette.Track(a_rgb);
			result.completed = true;
		}
		dmui::ui::PopID();
		return result;
	}
}
