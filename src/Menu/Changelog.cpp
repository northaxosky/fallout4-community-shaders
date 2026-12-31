#include "Log.h"
#include "Menu/ChangelogResource.h"
#include "Menu/Menu.h"
#include "Utils/ModuleResource.h"

#include <DearModdingUI/UI/Colors.h>
#include <DearModdingUI/UI/DrawList.h>

#include <algorithm>
#include <array>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	using dmui::ui::CalcTextSize;
	using dmui::ui::GetColorU32;
	using dmui::ui::Vec2;

	constexpr float kSmallText = 0.85f;

	struct ChangeKind
	{
		std::string_view heading;
		dmui::ui::Vec4 color;
	};

	// DearModdingUI's label colors; ABI 2 reports the accent as info.
	constexpr std::array kChangeKinds{
		ChangeKind{ "Added", { 0.36f, 0.75f, 0.47f, 1.0f } },
		ChangeKind{ "Changed", { 0.35f, 0.65f, 1.0f, 1.0f } },
		ChangeKind{ "Fixed", { 1.0f, 0.65f, 0.25f, 1.0f } },
		ChangeKind{ "Removed", { 1.0f, 0.42f, 0.42f, 1.0f } }
	};

	struct Change
	{
		std::string summary;
		std::string details;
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
		std::size_t changeCount{};
		bool open{};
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
				return { WithoutMarkup(a_text.substr(0, end)), WithoutMarkup(a_text.substr(end + kNameEnd.size())) };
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

	// The changes of every card start at one column, right of the widest label.
	[[nodiscard]] float LabelColumnWidth()
	{
		float widest = 0.0f;
		for (const auto& kind : kChangeKinds)
			widest = std::max(widest, CalcTextSize(kind.heading).x * kSmallText);
		return widest + dmui::ui::GetFontSize() * 3.0f;
	}

	void DrawKindLabel(const ChangeKind& a_kind, Vec2 a_position)
	{
		const float font = dmui::ui::GetFontSize();
		const Vec2 padding{ font * 0.5f, font * 0.14f };
		const Vec2 text{ CalcTextSize(a_kind.heading).x * kSmallText, font * kSmallText };
		// Centered on the first line of the changes beside it.
		const Vec2 origin{ a_position.x, a_position.y + (font - text.y) * 0.5f - padding.y };
		const auto list = dmui::ui::WindowDrawList();
		list.AddRectFilled(origin, { origin.x + text.x + padding.x * 2.0f, origin.y + text.y + padding.y * 2.0f }, GetColorU32(a_kind.color, 0.16f), font * 0.25f);
		list.AddText({ origin.x + padding.x, origin.y + padding.y }, GetColorU32(a_kind.color), a_kind.heading, text.y);
	}

	void DrawReleaseHeader(Release& a_release, float a_columnWidth, float a_padding)
	{
		constexpr float kVersionScale = 1.25f;
		const float font = dmui::ui::GetFontSize(), height = font * 1.4f;
		const auto origin = dmui::ui::GetCursorScreenPos();
		const float right = origin.x + dmui::ui::GetContentRegionAvail().x, textY = origin.y + (height - font) * 0.5f;
		// The highlight below covers the card's full width instead.
		for (const auto color : { dmui::ui::Color::kHeader, dmui::ui::Color::kHeaderHovered, dmui::ui::Color::kHeaderActive })
			dmui::ui::PushStyleColor(color, dmui::ui::Vec4{});
		if (dmui::ui::Selectable(("##" + a_release.version).c_str(), false, dmui::ui::SelectableFlags::kNone, { 0.0f, height }))
			a_release.open = !a_release.open;
		dmui::ui::PopStyleColor(3);

		const auto list = dmui::ui::WindowDrawList();
		if (dmui::ui::IsItemHovered())
			list.AddRectFilled({ origin.x - a_padding, origin.y - a_padding }, { right + a_padding, origin.y + height + a_padding }, GetColorU32(&DMUI_ThemeColors::accent, 0.12f), font * 0.25f);
		const auto muted = GetColorU32(&DMUI_ThemeColors::muted);
		list.AddText({ origin.x, origin.y + (height - font * kVersionScale) * 0.5f }, GetColorU32(dmui::ui::Color::kText), a_release.version, font * kVersionScale);
		const float countX = std::max(a_columnWidth, CalcTextSize(a_release.version).x * kVersionScale + font);
		list.AddText({ origin.x + countX, textY }, muted, std::format("{} change{}", a_release.changeCount, a_release.changeCount == 1 ? "" : "s"), font);
		list.AddText({ right - font * 1.6f - CalcTextSize(a_release.date).x, textY }, muted, a_release.date, font);

		// A chevron that points down while the card is open.
		const Vec2 center{ right - font * 0.6f, origin.y + height * 0.5f };
		const float half = font * 0.28f, depth = half * 0.5f;
		const auto points = a_release.open ?
		                        std::array{ Vec2{ center.x - half, center.y - depth }, Vec2{ center.x, center.y + depth }, Vec2{ center.x + half, center.y - depth } } :
		                        std::array{ Vec2{ center.x - depth, center.y - half }, Vec2{ center.x + depth, center.y }, Vec2{ center.x - depth, center.y + half } };
		list.AddPolyline(points, muted, false, font * 0.12f);
	}

	void DrawChanges(const ChangeGroup& a_group, float a_columnWidth, const auto& a_drawText)
	{
		const float font = dmui::ui::GetFontSize();
		const auto top = dmui::ui::GetCursorScreenPos();
		dmui::ui::WindowDrawList().AddLine(top, { top.x + dmui::ui::GetContentRegionAvail().x, top.y }, GetColorU32(dmui::ui::Color::kSeparator, 0.5f));
		dmui::ui::Dummy({ 0.0f, font * 0.8f });
		DrawKindLabel(*a_group.kind, dmui::ui::GetCursorScreenPos());
		dmui::ui::Indent(a_columnWidth);
		for (const auto& change : a_group.changes) {
			a_drawText(change.summary, { .wrapped = true });
			if (!change.details.empty())
				a_drawText(change.details, { .fontRole = DMUI_FONT_ROLE_SUBTEXT, .tone = dmui::TextTone::kMuted, .wrapped = true });
			dmui::ui::Dummy({ 0.0f, font * 0.6f });
		}
		dmui::ui::Unindent(a_columnWidth);
	}
}

namespace cs
{
	void Menu::DrawChangelog(dmui::Client& a_client)
	{
		const auto drawText = [&](std::string_view a_text, dmui::TextStyle a_style) {
			CheckHostResult(a_client, dmui::DrawStyledText(a_client, a_text, a_style), "draw changelog text");
		};
		const float columnWidth = LabelColumnWidth();
		dmui::ui::PushStyleVar(dmui::ui::StyleVar::kItemSpacing, Vec2{});
		for (auto& release : Changelog()) {
			const float left = dmui::ui::GetCursorScreenPos().x;
			if (const dmui::ui::PanelScope card{ ("changelog-" + release.version).c_str() }) {
				const float padding = dmui::ui::GetCursorScreenPos().x - left;
				DrawReleaseHeader(release, columnWidth, padding);
				if (release.open) {
					dmui::ui::Dummy({ 0.0f, padding });
					for (const auto& group : release.groups)
						DrawChanges(group, columnWidth, drawText);
				}
			}
			dmui::ui::Dummy({ 0.0f, dmui::ui::GetFontSize() * 0.4f });
		}
		dmui::ui::PopStyleVar();
	}
}
