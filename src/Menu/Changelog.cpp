#include "Log.h"
#include "Menu/ChangelogResource.h"
#include "Menu/Menu.h"
#include "Menu/UI.h"
#include "Utils/ModuleResource.h"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
	using cs::ui::Tone;

	struct ChangeKind
	{
		std::string_view heading;
		Tone tone;
	};

	// The tones of DearModdingUI's own changelog.
	constexpr std::array kChangeKinds{
		ChangeKind{ "Added", Tone::kSuccess },
		ChangeKind{ "Changed", Tone::kInfo },
		ChangeKind{ "Fixed", Tone::kWarning },
		ChangeKind{ "Removed", Tone::kError }
	};

	struct Change
	{
		std::string summary;
		std::string details;
		// The summary is a name, which the changelog gives new features.
		bool named = false;
	};

	struct ChangeGroup
	{
		const ChangeKind* kind{};
		std::vector<Change> changes;
	};

	struct Release
	{
		std::string version;
		// Empty for work that is not released yet.
		std::string date;
		std::vector<ChangeGroup> groups;
		std::uint32_t changeCount{};
		bool open = false;
	};

	[[nodiscard]] std::string WithoutMarkup(std::string_view a_text)
	{
		std::string plain{ a_text };
		std::erase_if(plain, [](char a_char) { return a_char == '*' || a_char == '`'; });
		return plain;
	}

	// The summary is a leading "**Name**: " or else the first sentence.
	[[nodiscard]] Change ParseChange(std::string_view a_text)
	{
		constexpr std::string_view kNameEnd{ "**: " };
		constexpr std::string_view kSentenceEnd{ ". " };
		if (a_text.starts_with("**")) {
			const auto end = a_text.find("**", 2);
			if (end != std::string_view::npos && a_text.substr(end).starts_with(kNameEnd))
				return { WithoutMarkup(a_text.substr(0, end)), WithoutMarkup(a_text.substr(end + kNameEnd.size())), true };
		}
		const auto stop = a_text.find(kSentenceEnd);
		if (stop == std::string_view::npos)
			return { WithoutMarkup(a_text), {} };
		return { WithoutMarkup(a_text.substr(0, stop + 1)), WithoutMarkup(a_text.substr(stop + kSentenceEnd.size())) };
	}

	[[nodiscard]] std::vector<Release> ParseChangelog(std::string_view a_text)
	{
		std::vector<Release> releases;
		const ChangeKind* kind{};
		for (const auto chunk : std::views::split(a_text, '\n')) {
			std::string_view line{ chunk.begin(), chunk.end() };
			if (line.ends_with('\r'))
				line.remove_suffix(1);

			if (line.starts_with("## [")) {
				constexpr std::string_view kDateMark{ "] - " };
				const auto date = line.find(kDateMark);
				releases.push_back({ .version = std::string{ line.substr(4, line.find(']') - 4) },
					.date = date == std::string_view::npos ? std::string{} : std::string{ line.substr(date + kDateMark.size()) } });
				kind = nullptr;
			} else if (line.starts_with("### ")) {
				// Groups under any other heading are for mod authors and stay out.
				const auto known = std::ranges::find(kChangeKinds, line.substr(4), &ChangeKind::heading);
				kind = known == kChangeKinds.end() ? nullptr : &*known;
			} else if (kind && !releases.empty() && line.starts_with("- ")) {
				auto& release = releases.back();
				if (release.groups.empty() || release.groups.back().kind != kind)
					release.groups.push_back({ kind, {} });
				release.groups.back().changes.push_back(ParseChange(line.substr(2)));
				++release.changeCount;
			}
		}
		std::erase_if(releases, [](const Release& a_release) { return a_release.changeCount == 0; });
		if (!releases.empty())
			releases.front().open = true;
		return releases;
	}

	[[nodiscard]] std::vector<Release>& Changelog()
	{
		static auto releases = [] {
			const auto text = cs::LoadRcData(IDR_CHANGELOG);
			if (!text) {
				cs::log::Get("cs.menu")->error("Changelog unavailable: {}", text.error());
				return std::vector<Release>{};
			}
			return ParseChangelog(*text);
		}();
		return releases;
	}
}

namespace cs
{
	namespace
	{
		// Right of the widest label, so every card's changes start at one column.
		constexpr float kLabelUnits = 5.0f;

		void DrawReleaseHeader(Release& a_release)
		{
			const auto header = ui::Canvas("header", { .heightUnits = 1.6f, .focusable = true });
			if (header.pressed)
				a_release.open = !a_release.open;
			ui::Draw([&](ui::Shapes& a_shapes) {
				const auto theme = ui::Theme();
				const auto metrics = ui::Metrics();
				const float unit = metrics.unit, font = metrics.fontSize, title = font * 1.25f;
				const float middle = header.At(0.0f, 0.5f).y, right = header.max.x;
				if (header.hovered || header.focused)
					a_shapes.RectFilled(header.min, header.max, ui::Fade(theme.accent, 0.12f), metrics.frameRounding);
				a_shapes.Text({ header.min.x, middle - title * 0.5f }, theme.text, a_release.version, title);
				a_shapes.Text({ header.min.x + kLabelUnits * unit, middle - font * 0.5f }, theme.muted, std::format("{} change{}", a_release.changeCount, a_release.changeCount == 1 ? "" : "s"), font);
				a_shapes.Text({ right - font * 1.6f - ui::MeasureText(a_release.date).x, middle - font * 0.5f }, theme.muted, a_release.date, font);

				// A chevron that points down while the card is open.
				const float x = right - font * 0.6f, half = font * 0.28f, depth = half * 0.5f;
				const auto points = a_release.open ?
				                        std::array{ ui::Vec2{ x - half, middle - depth }, ui::Vec2{ x, middle + depth }, ui::Vec2{ x + half, middle - depth } } :
				                        std::array{ ui::Vec2{ x - depth, middle - half }, ui::Vec2{ x + depth, middle }, ui::Vec2{ x - depth, middle + half } };
				a_shapes.Polyline(points, theme.muted, font * 0.12f);
			});
		}

		void DrawChanges(const ChangeGroup& a_group)
		{
			const ui::Id scope{ a_group.kind->heading };
			ui::Separator();
			for (const auto& [index, change] : std::views::enumerate(a_group.changes)) {
				if (index)
					ui::Spacing();
				const std::array cells{ ui::Units(kLabelUnits), ui::Fill() };
				if (const ui::Layout row{ std::format("summary-{}", index), cells }; row) {
					row.Next();
					if (index == 0) {
						const ui::Font subtext{ dmui::FontRole::kSubtext };
						ui::Text(a_group.kind->heading, { .tone = a_group.kind->tone, .badge = true });
					}
					row.Next();
					ui::Text(change.summary, { .wrap = true });
				}
				if (change.details.empty())
					continue;
				// Apart from the summary, or the label would center on both.
				if (const ui::Layout row{ std::format("details-{}", index), cells }; row) {
					row.Next();
					row.Next();
					const ui::Font subtext{ dmui::FontRole::kSubtext };
					ui::Text(change.details, { .tone = Tone::kMuted, .wrap = true });
				}
			}
		}
	}

	void Menu::DrawWhatsNew()
	{
		static const auto news = [] {
			std::pair<std::string, std::string> result;
			for (const auto& release : Changelog()) {
				auto names = release.groups | std::views::transform(&ChangeGroup::changes) | std::views::join | std::views::filter(&Change::named) | std::views::transform(&Change::summary);
				result.second = names | std::views::join_with(std::string_view(", ")) | std::ranges::to<std::string>();
				if (result.second.empty())
					continue;
				result.first = release.date.empty() ? "What's new" : std::format("What's new in {}", release.version);
				break;
			}
			return result;
		}();
		if (news.second.empty())
			return;
		if (const ui::Section section{ "home-whats-new", { .title = news.first, .icon = "sparkle" } }; section)
			ui::Text(std::format("{}. The Changelog page has the details.", news.second), { .wrap = true });
	}

	void Menu::DrawChangelog()
	{
		for (auto& release : Changelog()) {
			const ui::Panel card{ "changelog-" + release.version };
			if (!card)
				continue;
			DrawReleaseHeader(release);
			if (release.open) {
				for (const auto& group : release.groups)
					DrawChanges(group);
			}
		}
	}
}
