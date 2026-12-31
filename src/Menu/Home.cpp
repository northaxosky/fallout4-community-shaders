#include "Menu/Menu.h"

#include "Compat/Compat.h"
#include "Feature.h"
#include "Integrity.h"
#include "Menu/Section.h"
#include "Menu/SettingsLayout.h"

#include <array>
#include <format>
#include <ranges>
#include <span>
#include <string>

namespace
{
	dmui::TextTone StatusTone(DMUI_StatusSeverity a_severity)
	{
		switch (a_severity) {
		case DMUI_STATUS_SEVERITY_SUCCESS:
			return dmui::TextTone::kStatusSuccess;
		case DMUI_STATUS_SEVERITY_WARNING:
			return dmui::TextTone::kStatusWarning;
		case DMUI_STATUS_SEVERITY_ERROR:
			return dmui::TextTone::kStatusError;
		default:
			return dmui::TextTone::kStatusInfo;
		}
	}
}

namespace cs
{
	void Menu::DrawHome(dmui::Client& a_client)
	{
		if (!CheckHostResult(
				a_client,
				dmui::DrawStyledText(
					a_client,
					"Fallout 4 Community Shaders",
					{ .fontRole = DMUI_FONT_ROLE_TITLE }),
				"draw home title"))
			return;
		dmui::ui::TextWrapped(
			"Features ship disabled; "
			"choose which features to load in Advanced, then restart. "
			"Use Enabled on each loaded feature's page to toggle its effect live.");
		if (ui::Wumbo("Wumbo", _wumbo, _wumboState))
			(void)Save();

		DrawShaderFiles(a_client);
		DrawCompatibility(a_client);
		DrawFeatureOverview(a_client);
		DrawLinks(a_client);
		DrawFaq(a_client);
	}

	void Menu::DrawLinks(dmui::Client& a_client)
	{
		const ui::Section section{ "home-links", "Links" };
		if (!section)
			return;
		// Host icon data is immutable, so one lookup per icon suffices.
		static const char32_t githubGlyph =
			a_client.ResolveIconGlyph("GitHub", "github-logo").value_or(0);
		static const char32_t nexusGlyph =
			a_client.ResolveIconGlyph("Nexus Mods", "download-simple").value_or(0);
		static const char32_t discordGlyph =
			a_client.ResolveIconGlyph("Discord", "discord-logo").value_or(0);
		const std::array links{
			dmui::Link{
				.label = "GitHub",
				.external = {
					.targetKind = DMUI_EXTERNAL_TARGET_URI,
					.target = "https://github.com/northaxosky/fallout4-community-shaders" },
				.glyph = githubGlyph,
				.action = dmui::LinkAction::kOpenExternal },
			dmui::Link{ .label = "Nexus Mods", .external = { .targetKind = DMUI_EXTERNAL_TARGET_URI, .target = "https://www.nexusmods.com/fallout4/mods/109442" }, .glyph = nexusGlyph, .action = dmui::LinkAction::kOpenExternal }, dmui::Link{ .label = "Discord", .external = { .targetKind = DMUI_EXTERNAL_TARGET_URI, .target = "https://discord.com/invite/nkrQybAsyy" }, .glyph = discordGlyph, .action = dmui::LinkAction::kOpenExternal }
		};
		(void)CheckHostResult(
			a_client,
			a_client.DrawLinkRow("community-shaders-links", links),
			"draw project links");
		if (dmui::ui::Button("What's new"))
			host::HostClient::Get().SelectPage(host::HostPageKind::kChangelog);
	}

	void Menu::DrawFaq(dmui::Client& a_client)
	{
		const ui::Section section{ "home-faq", "FAQ" };
		if (!section)
			return;
		const std::array faq{
			dmui::FaqEntry{
				"Why is nothing enabled?",
				"Every feature ships disabled. Check it under Advanced > Load on startup, then restart." },
			dmui::FaqEntry{
				"Where are settings stored?",
				"FO4CommunityShaders.toml is created on first launch (in MO2, under Overwrite)." }
		};
		(void)CheckHostResult(
			a_client,
			a_client.DrawFaq("community-shaders-faq", faq),
			"draw FAQ");
	}

	void Menu::DrawShaderFiles(dmui::Client& a_client)
	{
		const auto* report = integrity::GetReport();
		const auto count = report ? report->changed.size() + report->missing.size() : 0;
		if (!count)
			return;
		constexpr std::size_t kMaxRows = 20;
		const auto title = std::format("{} shader file{} from this version", count, count == 1 ? " differs" : "s differ");
		(void)DrawSectionTable(a_client, { "home-shader-files", title.c_str(), "home-shader-files-table", "draw shader files table", "These files were changed by another mod or an update that didn't finish. Reinstall Community Shaders, or remove the other mod." }, [&] {
			std::size_t shown = 0;
			const auto drawRows = [&](std::span<const std::string_view> a_paths, const char* a_state) {
				for (const auto path : a_paths | std::views::take(kMaxRows - shown)) {
					const auto id = std::format("shader-file-{}", shown++);
					if (!ui::DrawRow(a_client, id.c_str(), std::string(path).c_str(), "", [&](auto&) {
							return CheckHostResult(
								a_client,
								dmui::DrawStyledText(a_client, a_state, { .tone = dmui::TextTone::kStatusError }),
								"draw shader file state");
						}))
						return false;
				}
				return true;
			};
			if (!drawRows(report->changed, "Changed") || !drawRows(report->missing, "Missing"))
				return false;
			return count == shown || ui::DrawRow(a_client, "shader-file-more", std::format("and {} more", count - shown).c_str(), "", [&](auto&) {
				return CheckHostResult(
					a_client,
					dmui::DrawStyledText(a_client, "The log lists every file.", {}),
					"draw shader file count");
			});
		});
	}

	void Menu::DrawCompatibility(dmui::Client& a_client)
	{
		const auto findings = compat::Findings();
		if (findings.empty())
			return;
		(void)DrawSectionTable(a_client, { "home-compatibility", "Compatibility", "home-compatibility-table", "draw compatibility table" }, [&] {
			for (const auto& [index, finding] : std::views::enumerate(findings)) {
				const auto id = std::format("compat-{}", index);
				const auto label = std::string(finding.rule.mod);
				if (!ui::DrawRow(a_client, id.c_str(), label.c_str(), finding.source.c_str(), [&](auto&) {
						return CheckHostResult(
							a_client,
							dmui::DrawStyledText(a_client, finding.rule.reason, { .wrapped = true }),
							"draw compatibility detail");
					}))
					return false;
			}
			return true;
		});
	}

	void Menu::DrawFeatureOverview(dmui::Client& a_client)
	{
		(void)DrawSectionTable(a_client, { "home-feature-status-section", "Feature status", "home-feature-status", "draw feature status table" }, [&] {
			for (const auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
				if (!feature || !feature->IsInMenu())
					continue;
				const auto& state = feature->GetState();
				const char* status = "Not loaded";
				DMUI_StatusSeverity severity = DMUI_STATUS_SEVERITY_INFO;
				switch (state.runtimeState) {
				case FeatureRuntimeState::kActive:
					status = "Loaded";
					severity = DMUI_STATUS_SEVERITY_SUCCESS;
					break;
				case FeatureRuntimeState::kDegraded:
					status = "Unavailable";
					severity = DMUI_STATUS_SEVERITY_WARNING;
					break;
				case FeatureRuntimeState::kFailed:
					status = "Failed";
					severity = DMUI_STATUS_SEVERITY_ERROR;
					break;
				default:
					break;
				}
				const auto id = std::format("feature-status-{}", feature->GetName());
				const auto label = std::string(feature->GetDisplayName());
				if (!ui::DrawRow(a_client, id.c_str(), label.c_str(), "", [&](auto&) {
						if (!CheckHostResult(
								a_client,
								dmui::DrawStyledText(
									a_client,
									status,
									{ .tone = StatusTone(severity) }),
								"draw feature status"))
							return false;
						if (!state.detail.empty() &&
							!CheckHostResult(
								a_client,
								dmui::DrawStyledText(
									a_client,
									state.detail,
									{ .wrapped = true }),
								"draw feature status detail"))
							return false;
						return true;
					}))
					return false;
			}
			return true;
		});
	}
}
