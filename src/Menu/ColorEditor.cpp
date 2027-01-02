#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cs::ui
{
	namespace
	{
		constexpr std::string_view kPaletteKey = "color_palette";
		constexpr std::size_t kPaletteSize = 16;

		struct PaletteSettings
		{
			settings::StringList favorites;
			settings::StringList recents;
		};

		constexpr settings::Schema kPaletteSchema{
			std::tuple{
				settings::StringListField{ "favorites", "Favorite colors in every color popup, as #RRGGBB; the first 16 show.", &PaletteSettings::favorites },
				settings::StringListField{ "recents", "Recent colors in every color popup, newest first.", &PaletteSettings::recents } }
		};

		// UI thread only.
		struct Palette
		{
			std::vector<util::Rgb> favorites;
			std::vector<util::Rgb> recents;
			// The open popup already holds the newest recent color.
			bool tracked = false;
			// The control whose popup is open, and whether it holds an unfinished edit.
			std::string open;
			bool editing = false;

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
				Save();
			}

			void Save() const
			{
				const PaletteSettings values{ Format(favorites), Format(recents) };
				const std::array path{ std::string_view("menu"), kPaletteKey };
				if (const auto saved = feature_config::UpdateOwnedSettings(path, settings::SerializeFull(kPaletteSchema, values)); !saved)
					cs::Menu::ShowToast(saved.error, 6.0f, dmui::Severity::kError);
			}

		private:
			Palette()
			{
				const auto root = feature_config::GetRoot();
				const auto* menu = root["menu"].as_table();
				if (!menu)
					return;
				const auto saved = settings::ParseCoreSection(kPaletteSchema, *menu, kPaletteKey);
				favorites = Parse(saved.favorites);
				recents = Parse(saved.recents);
			}

			static settings::StringList Format(const std::vector<util::Rgb>& a_colors)
			{
				settings::StringList texts;
				for (const auto& color : a_colors)
					texts.push_back(util::FormatHexColor(color));
				return texts;
			}

			static std::vector<util::Rgb> Parse(const settings::StringList& a_texts)
			{
				std::vector<util::Rgb> colors;
				for (const auto& text : a_texts) {
					if (const auto color = util::ParseHexColor(text); color && colors.size() < kPaletteSize)
						colors.push_back(*color);
				}
				return colors;
			}
		};

		Edit DrawPicker(util::Rgb& a_rgb)
		{
			auto& palette = Palette::Get();
			std::vector<ColorPreset> presets;
			for (const auto& color : palette.favorites)
				presets.push_back({ "Favorite", util::PackRgba(color) });
			for (const auto& color : palette.recents)
				presets.push_back({ "Recent", util::PackRgba(color) });
			auto packed = util::PackRgba(a_rgb);
			const auto edit = ColorEdit("color", packed, { .presets = presets });
			a_rgb = util::UnpackRgb(packed);

			auto& favorites = palette.favorites;
			const bool saved = std::ranges::contains(favorites, a_rgb);
			if (Button({ .label = saved ? "Remove from Favorites" : "Add to Favorites", .id = "favorite", .enabled = saved || favorites.size() < kPaletteSize })) {
				if (saved)
					std::erase(favorites, a_rgb);
				else
					favorites.push_back(a_rgb);
				palette.Save();
			}
			return edit;
		}
	}

	settings::Section ColorPaletteSection()
	{
		return { { "menu", std::string(kPaletteKey) }, settings::MakeSchemaView(kPaletteSchema) };
	}

	Edit EditColor(const std::string& a_id, util::Rgb& a_rgb)
	{
		auto& palette = Palette::Get();
		const Id scope{ a_id };
		const auto swatch = Canvas("swatch", { .heightUnits = 1.3f, .focusable = true });
		Draw([&](Shapes& a_shapes) {
			const float rounding = Metrics().frameRounding;
			a_shapes.RectFilled(swatch.min, swatch.max, util::PackRgba(a_rgb), rounding);
			// The border keeps a color near the background visible.
			a_shapes.Rect(swatch.min, swatch.max, Fade(Theme().text, swatch.hovered ? 0.8f : 0.4f), rounding);
		});
		TooltipText(util::FormatHexColor(a_rgb));
		if (swatch.pressed) {
			palette.open = a_id;
			palette.tracked = palette.editing = false;
		}
		if (palette.open != a_id)
			return {};

		Edit result;
		bool open = true;
		if (const Popup popup{ "popup", open }; popup) {
			if (const Layout width{ "width", { Units(16.0f) } }; width) {
				width.Next();
				result = DrawPicker(a_rgb);
			}
		}
		palette.editing = (palette.editing || result.changed) && !result.completed;
		if (!open) {
			palette.open.clear();
			// A click outside closes the popup before its control can report.
			result.completed |= std::exchange(palette.editing, false);
		}
		if (result.completed)
			palette.Track(a_rgb);
		return result;
	}

	Edit EditColor(const std::string& a_id, settings::Float3& a_color)
	{
		const auto before = util::UnpackRgb(Pack({ a_color[0], a_color[1], a_color[2] }));
		auto after = before;
		const auto edit = EditColor(a_id, after);
		// An unedited channel keeps its exact value.
		for (std::size_t i = 0; i < a_color.size(); ++i) {
			if (after[i] != before[i])
				a_color[i] = static_cast<float>(after[i]) / 255.0f;
		}
		return edit;
	}
}
