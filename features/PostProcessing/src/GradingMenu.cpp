#include "GradingMenu.h"
#include "GradePreset.h"
#include "Grading.h"
#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"

#include <fstream>

namespace cs::features::post_processing
{
	namespace
	{
		void DrawOpenDrt(settings::SettingsEdit& edit, Settings& s, const Settings& defaults)
		{
			const ui::Section section{ "post-drt", { .title = "OpenDRT", .collapsible = true, .collapsed = true } };
			if (!section)
				return;
			auto preset = [&](const char* label, const auto& list) {
				std::vector<ui::Option<int>> options{ { -1, "Choose a preset", false } };
				for (const auto& item : list)
					options.push_back({ static_cast<int>(options.size()) - 1, std::string(item.label) });
				int selected = -1;
				if (ui::PickChoice<int>({ label, { .label = label } }, selected, options) && selected >= 0) {
					const auto& values = list[static_cast<std::size_t>(selected)].values;
					for (std::size_t i = 0; i < values.size(); ++i)
						(s.*kOpenDrtRows[1 + i / 8])[i % 8] = values[i];
					edit.Apply({ true, true });
				}
			};
			preset("Apply look", kLooks);
			preset("Apply tone scale", kTones);
			for (std::size_t i = 2; i < kDrtParams.size(); ++i) {
				auto member = kOpenDrtRows[i / 8];
				auto& v = (s.*member)[i % 8];
				auto initial = (defaults.*member)[i % 8];
				const auto& desc = kDrtParams[i];
				const auto id = std::format("drt-{}", i);
				if (desc.integral && desc.maximum == 1) {
					bool checked = v != 0;
					if (edit.Apply(ui::EditSetting({ id, { .label = desc.label } }, checked, initial != 0)))
						v = checked ? 1.f : 0.f;
				} else if (desc.integral) {
					constexpr std::array surrounds{ "Dark", "Dim", "Bright" };
					constexpr std::array whites{ "D93", "D75", "D65", "D60", "D55", "D50" };
					const auto labels = i == 3 ? std::span<const char* const>{ surrounds } : std::span<const char* const>{ whites };
					std::vector<ui::Option<float>> options;
					for (auto label : labels) options.push_back({ static_cast<float>(options.size()), label });
					edit.Apply(ui::EditChoice({ id, { .label = desc.label } }, v, initial, options));
				} else
					edit.Apply(ui::EditSetting({ id, { .label = desc.label, .format = "%.4f" } }, v, initial, { desc.minimum, desc.maximum }));
			}
		}
	}
	void DrawGrading(settings::SettingsEdit& edit, settings::LiveSettings<kSchema>& live, Grading* grading)
	{
		const auto field = edit.Bind(live);
		const auto defaults = live.DefaultSettings();
		auto& s = field.Values();
		const auto slider = [&](std::string_view label, float& x, float initial, float low, float high) {
			return edit.Apply(ui::EditSetting({ label, { .label = label, .format = "%.3f" } }, x, initial, { low, high }));
		};
		const auto choice = [&](unsigned Settings::* member, std::initializer_list<const char*> labels) {
			std::vector<ui::Option<unsigned>> options;
			for (auto label : labels) options.push_back({ static_cast<unsigned>(options.size()), label });
			field.Choice(member, options);
		};
		const auto exposure = [&](const char* label, float& multiplier) {
			float stops = std::log2(multiplier);
			if (slider(label, stops, 0, -4, 4)) {
				multiplier = std::exp2(stops);
				return true;
			}
			return false;
		};
		if (const ui::Section section{ "post-colour", { .title = "Colour grading and tone mapping" } }; section) {
			static const char* importMessage = nullptr;
			if (ui::Button({ .label = "Use Fallout 4 image space" })) {
				UseGameImageSpace(s);
				importMessage = nullptr;
				edit.Apply({ true, true });
			}
			if (ui::Button({ .label = "Use Skyrim grading defaults" })) {
				UseSkyrimGrade(s);
				importMessage = nullptr;
				edit.Apply({ true, true });
			}
			static const std::filesystem::path path{ "Data/F4SE/Plugins/FO4CommunityShaders/PostProcessing" };
			static const auto baseline = path / "PostProcessing.json";
			static const auto interior = path / "Default Post Processing_PostProcessing.json";
			// Optional imports come from the user's mod list. Avoid probing the VFS every frame.
			static const bool hasPreset = [] {
				std::error_code ec;
				return std::filesystem::is_regular_file(baseline, ec) && std::filesystem::is_regular_file(interior, ec);
			}();
			const auto probe = [grading](const std::string& name) { return !grading || grading->CanLoadLut(name); };
			bool fallback = false;
			const auto imported = [&](bool ok, const char* error) {
				importMessage = ok ? nullptr : error;
				if (ok) {
					if (fallback)
						importMessage = "Unknown Skyrim tone mapper. Using GT7 (original).";
					edit.Apply({ true, true });
				}
			};
			if (ui::Button({ .label = "Import Skyrim grade" })) {
				std::ifstream stream(baseline);
				imported(ApplySkyrimGrade(s, stream, probe, &fallback), "Check the grade in PostProcessing/PostProcessing.json. No settings changed.");
			}
			if (ui::Button({ .label = "Import display and finishing LUTs" })) {
				std::ifstream stream(baseline);
				imported(ApplyGradeLuts(s, stream, probe), "Check the LUT states in PostProcessing/PostProcessing.json. No settings changed.");
			}
			if (hasPreset && ui::Button({ .label = "Import grade and exposure" }))
				imported(ApplyGradePreset(s, baseline, interior, probe, &fallback), "Check the grade and interior JSON files. No settings changed.");
			if (ui::Button({ .label = "Import Skyrim scene lighting" })) {
				std::error_code ec;
				const auto folder = std::filesystem::is_directory(path / "Baseline", ec) ? path : path / "Default Post Processing";
				imported(ApplySkyrimScenePack(s, folder, probe, &fallback),
					"Check Baseline, InteriorOnly and all six TimeOfDay files under PostProcessing. No settings changed.");
			}
			if (importMessage)
				ui::Text(importMessage);
			field(&Settings::skipLUT);
			field(&Settings::native_hdr);
			field(&Settings::enableAutoHDR);
			field(&Settings::use_gt7);
			if (s.use_gt7) {
				field(&Settings::enableTonemap);
				if (s.enableTonemap) {
					if (field.Choice(&Settings::currentTonemapper))
						s.tonemapParams = {};
					if (s.currentTonemapper != CurveId::kOpenDRT) {
						const auto& curve = kCurveParams[static_cast<unsigned>(s.currentTonemapper)];
						auto params = s.CurveValues();
						bool changed = exposure("Curve exposure (EV)", params[0]);
						for (std::size_t i = 0; i < curve.controls.size(); ++i) {
							const auto& desc = curve.controls[i];
							if (desc.label.empty())
								break;
							const auto id = std::format("curve-{}", i);
							changed |= edit.Apply(ui::EditSetting({ id, { .label = desc.label, .format = "%.4f" } }, params[i + 1], curve.defaults[i + 1], { desc.minimum, desc.maximum }));
						}
						if (changed)
							s.tonemapParams = params == curve.defaults ? settings::Float8{} : params;
					}
				}
			}
			field(&Settings::exposure_ev, { .format = "%+.2f" });
			field(&Settings::contrast);
			field(&Settings::pivot);
			field(&Settings::saturation);
			field(&Settings::input_gamma);
			field(&Settings::output_gamma);
			field(&Settings::gameTintBlend);
			field(&Settings::gameFadeBlend);
			field(&Settings::gameCinematicBlend);
		}
		if (s.use_gt7 && s.enableTonemap && s.currentTonemapper == CurveId::kOpenDRT)
			DrawOpenDrt(edit, s, defaults);
		if (const ui::Section section{ "post-curve", { .title = "Curve preview", .collapsible = true, .collapsed = true } }; section && grading) {
			if (s.skipLUT)
				ui::Text("Turn off Grade per pixel to preview the LUT.");
			else if (const auto curves = grading->Preview()) {
				constexpr std::array labels{ "Red", "Green", "Blue" };
				float peak = 1;
				for (const auto& samples : *curves)
					peak = std::max(peak, std::ranges::max(samples));
				ui::Text(std::format("Neutral input from black to highlights. Linear output up to {:.2f}.", peak));
				for (size_t i = 0; i < labels.size(); ++i) {
					const auto& line = (*curves)[i];
					ui::Plot(labels[i], line, { .max = peak, .heightUnits = 3.0f, .overlayText = labels[i] });
				}
			} else
				ui::Text("Waiting for the next graded frame.");
		}
		if (const ui::Section section{ "post-space", { .title = "Working space and white balance", .collapsible = true, .collapsed = true } }; section) {
			choice(&Settings::processColorSpace, { "sRGB", "BT.709", "BT.2020", "DCI-P3", "XYZ", "ACEScg" });
			field(&Settings::useLog);
			if (s.useLog) {
				choice(&Settings::logType, { "ACEScct", "ARRI LogC4", "Sony S-Log3" });
				if (!s.use_gt7 || !s.enableTonemap)
					field(&Settings::invertLog);
			}
			exposure("Working exposure (EV)", s.exposureTemperatureTint[0]);
			edit.Apply(ui::EditSetting({ "temperature", { .label = "Temperature", .format = "%.0f K", .scale = 100 } }, s.exposureTemperatureTint[1], 65.f, { 10, 150 }));
			slider("Tint", s.exposureTemperatureTint[2], 0, -1, 1);
			field(&Settings::channel_contrast);
			field(&Settings::channel_pivot);
			field(&Settings::slope);
			field(&Settings::power);
			field(&Settings::cdlOffset);
		}
		if (const ui::Section section{ "post-mixer", { .title = "OKLCH colour mixer", .collapsible = true, .collapsed = true } }; section) {
			slider("Perceptual saturation", s.oklchSaturation[0], 1, 0, 2);
			slider("Vibrance", s.oklchSaturation[1], 1, 0, 3);
			slider("Hue shift", s.oklchSaturation[2], 0, -1, 1);
			for (auto member : kMixer) field(member);
		}
		if (const ui::Section section{ "post-ranges", { .title = "Shadows, midtones and highlights", .collapsible = true, .collapsed = true } }; section) {
			field(&Settings::shadowsGain);
			field(&Settings::shadowsOffset);
			field(&Settings::midtonesGain);
			field(&Settings::midtonesOffset);
			field(&Settings::highlightsGain);
			field(&Settings::highlightsOffset);
			constexpr std::array names{ "Shadow start", "Shadow end", "Highlight start", "Highlight end" };
			for (std::size_t i = 0; i < names.size(); ++i)
				slider(names[i], s.shadowsHighlightsRange[i], defaults.shadowsHighlightsRange[i], 0, 1);
		}
		if (const ui::Section section{ "post-ldr", { .title = "Lift, gamma and gain", .collapsible = true, .collapsed = true } }; section) {
			field(&Settings::skipLDR);
			if (!s.skipLDR) {
				constexpr std::array labels{ "Luma", "Red", "Green", "Blue" };
				for (auto member : { &Settings::lift, &Settings::gamma, &Settings::gain }) {
					const auto& desc = kSchema.Find(member);
					const float low = member == &Settings::lift ? -1.f : member == &Settings::gamma ? -1.5f :
					                                                                                  0.f;
					for (std::size_t i = 0; i < 4; ++i)
						slider(std::format("{} ({})", desc.description, labels[i]), (s.*member)[i], (defaults.*member)[i], low, low == 0 ? 2.f : -low);
				}
			}
		}
		if (const ui::Section section{ "post-display-lut", { .title = "Display and finishing LUTs", .collapsible = true, .collapsed = true } }; section) {
			ui::Text("Use paths relative to FO4CommunityShaders/LUTs. A weight of zero disables a file.");
			ui::Text("Display LUTs replace part of the grade. Finishing LUTs run after tone mapping.");
			if (!s.use_gt7)
				ui::Text("Enable custom tone mapping for scene-linear display LUTs.");
			for (std::size_t i = 0; i < kGradeSlots.size(); ++i) {
				const auto& slot = kGradeSlots[i];
				field(slot.display);
				if (!(s.*slot.display).empty()) {
					slider(std::format("Display weight {}", i + 1), s.displayLutWeights[i], 0, 0, 1);
					choice(slot.input, { "sRGB", "BT.709", "BT.2020", "DCI-P3", "XYZ", "ACEScg" });
					choice(slot.output, { "sRGB", "BT.709", "BT.2020", "DCI-P3", "XYZ", "ACEScg" });
					choice(slot.transfer, { "Linear", "ACEScct", "ARRI LogC4", "Sony S-Log3" });
					field(slot.hdr);
				}
				field(slot.finishing);
				if (!(s.*slot.finishing).empty()) {
					slider(std::format("Finishing weight {}", i + 1), s.finishingLutWeights[i], 0, 0, 1);
					slider(std::format("Finishing strength {}", i + 1), s.finishingLutStrength[i], 1, 0, 1);
				}
			}
			if (grading && ui::Button({ .label = "Reload grading LUTs" }))
				grading->Reload();
		}
		if (const ui::Section section{ "post-scene-lighting", { .title = "Skyrim scene lighting", .collapsible = true, .collapsed = true } }; section) {
			ui::Text("The scene import includes colour grading, exposure, bloom, lens flares and vignette.");
			field(&Settings::ease_weather);
			field(&Settings::skyrim_scenes);
			if (s.skyrim_scenes) {
				if (s.TimeOfDayExposure || s.camera_exposure)
					ui::Text("The camera or outdoor image space overrides these meter ranges.");
				for (std::size_t i = 0; i < kPeriodRanges.size(); ++i) {
					const auto member = kPeriodRanges[i];
					auto& range = s.*member;
					const auto& initial = defaults.*member;
					slider(std::format("{} minimum EV100", kScenePeriods[i]), range[0], initial[0], -10, 21);
					slider(std::format("{} maximum EV100", kScenePeriods[i]), range[1], initial[1], -10, 21);
				}
				field(&Settings::InteriorBloomThreshold);
				field(&Settings::InteriorFlareThreshold);
			}
		}
		if (const ui::Section section{ "post-lut", { .title = "External LUT", .collapsible = true, .collapsed = true } }; section) {
			field(&Settings::LutPath, { .help = "DDS, PNG or BMP. Relative paths start in the Fallout 4 folder." });
			field(&Settings::lut_strength, { .help = "Blend the external LUT with the graded image. Zero keeps the base grade." });
			// A scene can supply the active LUT even when the base path is empty.
			if (grading) {
				const auto type = grading->LutType();
				if (ui::Button({ .label = "Reload LUT" }))
					grading->Reload();
				if (type < 0 && !s.LutPath.empty())
					ui::Text("No active LUT. Check the path, format and scene overrides.");
				if (type >= 0 && s.LutPath.empty())
					ui::Text("The current scene supplies the LUT.");
				if (type == 0)
					field(&Settings::lut_per_channel);
			}
			field(&Settings::InputMin);
			field(&Settings::InputMax);
		}
	}
}
