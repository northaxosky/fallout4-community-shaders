#include "Menu/Menu.h"

#include "Compat/Compat.h"
#include "Feature.h"
#include "Host/HostClient.h"
#include "Host/ShaderCompileOverlay.h"
#include "Integrity.h"
#include "Menu/SettingWidgets.h"
#include "Settings/FeatureConfig.h"

#include <array>
#include <format>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cs
{
	namespace
	{
		void DrawLinks()
		{
			const ui::Section section{ "home-links", { .title = "Links" } };
			if (!section)
				return;
			static constexpr std::array links{
				ui::Link{ .label = "GitHub", .open = { .target = "https://github.com/northaxosky/fallout4-community-shaders" }, .icon = "github-logo" },
				ui::Link{ .label = "Nexus Mods", .open = { .target = "https://www.nexusmods.com/fallout4/mods/109442" }, .icon = "download-simple" },
				ui::Link{ .label = "Discord", .open = { .target = "https://discord.com/invite/nkrQybAsyy" }, .icon = "discord-logo" }
			};
			ui::LinkRow("community-shaders-links", links);
		}

		void DrawFaq()
		{
			const ui::Section section{ "home-faq", { .title = "FAQ" } };
			if (!section)
				return;
			static constexpr std::array faq{
				ui::FaqEntry{ "nothing-enabled", "Why is nothing enabled?", "Every feature ships off. Turn it on in Advanced under Load at Boot, then restart." },
				ui::FaqEntry{ "settings-file", "Where are settings stored?", "FO4CommunityShaders.toml is created on first launch (in MO2, under Overwrite)." }
			};
			ui::Faq("community-shaders-faq", faq);
		}

		void DrawShaderFiles()
		{
			const auto* report = integrity::GetReport();
			const auto count = report ? report->changed.size() + report->missing.size() : 0;
			if (!count)
				return;
			constexpr std::size_t kMaxRows = 20;
			const auto title = std::format("{} shader file{} from this version", count, count == 1 ? " differs" : "s differ");
			const ui::Section section{ "home-shader-files", { .title = title } };
			if (!section)
				return;
			ui::Text("These files were changed by another mod or an update that didn't finish. Reinstall Community Shaders, or remove the other mod.", { .wrap = true });
			std::size_t shown = 0;
			const auto drawRows = [&](std::span<const std::string_view> a_paths, const char* a_state) {
				for (const auto path : a_paths | std::views::take(kMaxRows - shown))
					ui::DrawTextField({ std::format("shader-file-{}", shown++), { .label = path } }, a_state, ui::Tone::kError);
			};
			drawRows(report->changed, "Changed");
			drawRows(report->missing, "Missing");
			if (count > shown)
				ui::DrawTextField({ "shader-file-more", { .label = std::format("and {} more", count - shown) } }, "The log lists every file.");
		}

		void DrawFailedShaders()
		{
			using host::ShaderCompileOverlay;
			const auto failed = ShaderCompileOverlay::FailedShaders();
			if (!failed)
				return;
			auto& hidden = ShaderCompileOverlay::hideFailures;
			if (ui::DrawButtonField({ "home-failed-shaders", { .label = std::format("Failed shaders: {}", failed), .help = "Their effects look like the base game or are missing. The Community Shaders log names each one." } },
					hidden ? "Show Errors" : "Hide Errors"))
				hidden = !hidden;
		}

		void DrawCompatibility()
		{
			const auto findings = compat::Findings();
			if (findings.empty())
				return;
			const ui::Section section{ "home-compatibility", { .title = "Compatibility" } };
			if (!section)
				return;
			for (const auto& [index, finding] : std::views::enumerate(findings))
				ui::DrawTextField({ std::format("compat-{}", index), { .label = finding.rule.mod, .help = finding.source } }, finding.rule.reason);
		}

		struct FeatureStatus
		{
			const char* text;
			std::uint32_t ui::ThemeTokens::* color;
		};

		FeatureStatus StatusOf(FeatureRuntimeState a_state)
		{
			switch (a_state) {
			case FeatureRuntimeState::kActive:
				return { "Loaded", &ui::ThemeTokens::success };
			case FeatureRuntimeState::kDegraded:
				return { "Unavailable", &ui::ThemeTokens::warning };
			case FeatureRuntimeState::kFailed:
				return { "Failed", &ui::ThemeTokens::error };
			default:
				return { "Not loaded", &ui::ThemeTokens::info };
			}
		}

		void DrawFeatureOverview()
		{
			const ui::Section section{ "home-feature-status-section", { .title = "Feature status" } };
			if (!section)
				return;
			for (const auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
				if (!feature)
					continue;
				const auto& state = feature->GetState();
				const bool failed = state.runtimeState == FeatureRuntimeState::kFailed || state.runtimeState == FeatureRuntimeState::kDegraded;
				if (!feature->IsInMenu() && !failed)
					continue;
				const auto status = StatusOf(state.runtimeState);
				const std::string name(feature->GetDisplayName());
				const ui::Field field{ std::format("feature-status-{}", feature->GetName()), { .fullSpan = true } };
				if (!field)
					continue;
				// A field's own label takes no clicks, so the row draws the name.
				const auto row = ui::Canvas("row", { .heightUnits = 1.6f, .focusable = true });
				if (row.pressed)
					host::HostClient::Get().SelectPage(*feature);
				ui::Draw([&](ui::Shapes& a_shapes) {
					const auto theme = ui::Theme();
					const auto metrics = ui::Metrics();
					const float top = row.At(0.0f, 0.5f).y - metrics.fontSize * 0.5f;
					if (row.hovered || row.focused)
						a_shapes.RectFilled(row.min, row.max, ui::Fade(theme.accent, 0.12f), metrics.frameRounding);
					a_shapes.Text({ row.min.x, top }, theme.text, name);
					a_shapes.Text({ row.At(0.6f, 0.0f).x, top }, theme.*status.color, status.text);
				});
				if (!state.detail.empty())
					ui::Text(state.detail, { .tone = ui::Tone::kMuted, .wrap = true });
			}
		}
	}

	void Menu::DrawRestarts()
	{
		std::vector<std::string_view> names;
		for (const auto* feature : FeatureManager::Get().GetRegisteredFeatures()) {
			const auto key = feature->GetConfigKey();
			if (feature->IsInMenu() && (_startupLoads.RequiresRestart(key, feature_config::LoadsAtStartup(key)) || !feature->RestartPending().empty()))
				names.push_back(feature->GetDisplayName());
		}
		if (names.empty())
			return;
		ui::DrawTextField({ "home-restarts", { .label = std::format("Restart needed for {} feature{}", names.size(), names.size() == 1 ? "" : "s"), .help = "Load at Boot or a setting that needs a restart changed." } },
			names | std::views::join_with(std::string_view(", ")) | std::ranges::to<std::string>(), ui::Tone::kWarning);
	}

	void Menu::DrawHome()
	{
		if (const ui::Layout row{ "home-title", { ui::Fill(), ui::Fit() } }; row) {
			row.Next();
			{
				const ui::Font title{ dmui::FontRole::kTitle };
				ui::Text("Fallout 4 Community Shaders");
			}
			row.Next();
			if (ui::Wumbo("Wumbo", _wumbo, _wumboState))
				static_cast<void>(Save());
		}
		ui::Text(
			"Features ship off. Turn them on in Advanced under Load at Boot, then restart. "
			"After that, Enabled on a feature's page switches its effect while you play.",
			{ .wrap = true });

		DrawRestarts();
		DrawFailedShaders();
		DrawShaderFiles();
		DrawEnabledPresets();
		DrawWhatsNew();
		DrawCompatibility();
		DrawFeatureOverview();
		DrawLinks();
		DrawFaq();
	}
}
