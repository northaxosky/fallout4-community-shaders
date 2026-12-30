#include "Camera.h"
#include "Feature.h"
#include "Grading.h"
#include "GradingMenu.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "PostProcessingSettings.h"
#include "Render/Annotation.h"
#include "Render/CinematicPass.h"
#include "Render/FrameProfiler.h"
#include "Render/RenderExtents.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedDataLayout.h"
#include "SceneEffects.h"
#include "Scenes.h"
#include "Telemetry/Telemetry.h"
#include "Utils/ShaderCompile.h"

#include <F4SE/API.h>
#include <F4SE/Interfaces.h>
#include <RE/I/ImageSpaceManager.h>
#include <RE/P/PlayerCamera.h>

#include <atomic>
#include <cmath>
#include <stdexcept>
#include <vector>
#include <winrt/base.h>

namespace cs::features
{
	namespace
	{
		using Settings = post_processing::Settings;

		void DrawImageSpace()
		{
			const ui::Section section{ "post-image-space", "Live image space", ui::Collapsible{} };
			if (!section)
				return;
			const auto* manager = RE::ImageSpaceManager::GetSingleton();
			if (!manager || render::GetFrameState().mainOrLoading) {
				dmui::ui::Text("Load a scene to see the game's image space.");
				return;
			}

			// Read the resolved base and active modifiers, including weather and interior transitions.
			const auto& data = manager->currentEOFData;
			const auto& hdr = data.baseData.hdrData;
			const auto& film = data.baseData.cinematicData;
			const auto& tint = data.baseData.tintData;
			const auto& depth = data.baseData.dofData;
			dmui::ui::Text("Fallout 4 values before the Post Processing grade");
			dmui::ui::Text("Saturation %.3f   Brightness %.3f   Contrast %.3f", film.saturation, film.brightness, film.contrast);
			dmui::ui::Text("Tint %.3f   RGB (%.3f, %.3f, %.3f)", tint.amount, tint.color.red, tint.color.green, tint.color.blue);
			dmui::ui::Text("Exposure range %.3f to %.3f   Adaptation speed %.3f", hdr.autoExposureMin, hdr.autoExposureMax, hdr.eyeAdaptSpeed);
			dmui::ui::Text("Middle grey %.3f   Tonemap E %.3f", hdr.middleGray, hdr.tonemapE);
			dmui::ui::Text("Bloom threshold %.3f   Scale %.3f", hdr.bloomThreshold, hdr.bloomScale);
			dmui::ui::Text("Sunlight %.3f   Sky %.3f", hdr.sunlightScale, hdr.skyScale);
			dmui::ui::Text("Base DoF strength %.3f   Distance %.3f   Range %.3f   Mode %.0f", depth.strength, depth.distance, depth.range, depth.mode);

			const auto& mod = data.modData;
			const auto& dof = mod.depthOfField;
			dmui::ui::Text("Active modifiers");
			dmui::ui::Text("Fade %.3f   RGB (%.3f, %.3f, %.3f)", mod.fadeAmount, mod.fadeR, mod.fadeG, mod.fadeB);
			dmui::ui::Text("Blur radius %.3f   Double vision %.3f   Motion blur %.3f", mod.blurRadius, mod.doubleVisionStrength, mod.motionBlurStrength);
			dmui::ui::Text("Radial blur %.3f   Centre (%.3f, %.3f)", mod.radiusBlurStrength, mod.radiusBlurCenterX, mod.radiusBlurCenterY);
			dmui::ui::Text("Ramp up from %.3f over %.3f   Ramp down from %.3f over %.3f", mod.radiusBlurStart, mod.radiusBlurRampUp, mod.radiusBlurDownStart, mod.radiusBlurRampDown);
			dmui::ui::Text("DoF strength %.3f   Distance %.3f   Range %.3f   Mode %.0f", dof.strength, dof.distance, dof.range, dof.mode);
			dmui::ui::Text("Vignette strength %.3f   Radius %.3f   Bokeh %s", dof.vignetteStrength, dof.vignetteRadius, manager->useBokehDepthOfField ? "on" : "off");
		}

		winrt::com_ptr<ID3D11PixelShader> CompileTonemap(ID3D11Device* a_device, bool a_fade)
		{
			std::vector<std::pair<const char*, const char*>> defines{
				{ REX::FModule::IsRuntimeOG() ? "OG" : (REX::FModule::IsRuntimeAE() ? "AE" : "NG"), "1" }
			};
			if (a_fade)
				defines.emplace_back("FADE", "1");
			std::string error;
			const auto blob = util::CompileShaderToBlob(L"Data\\Shaders\\FO4\\PostProcessing\\Tonemap.ps.hlsl", defines, "ps_5_0", "main", &error);
			if (!blob)
				throw std::runtime_error("Post Processing tonemap compilation failed. " + error);
			winrt::com_ptr<ID3D11PixelShader> shader;
			DX::ThrowIfFailed(a_device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put()));
			render::annotation::SetName(shader.get(), a_fade ? "PostProcessing/CinematicFade" : "PostProcessing/Cinematic");
			return shader;
		}

		class PostProcessing final : public ShaderInjectionFeature
		{
		public:
			static PostProcessing* GetSingleton()
			{
				static PostProcessing instance;
				return &instance;
			}

			std::string_view GetName() const override { return "PostProcessing"; }
			std::string_view GetDisplayName() const override { return "Post Processing"; }
			std::string GetCategory() const override { return FeatureCategories::kDisplay; }
			std::string GetFeatureSummary() const override
			{
				return "Adjust tone mapping, colour, exposure, blur and lens effects. Switch off to use Effects11 when available.";
			}

			weather::Profiles* GetWeatherProfiles() override { return &_scenes.profiles; }

			bool Configure(const toml::table& config, std::string& error) override
			{
				return _live.Configure(config, error) && _scenes.profiles.Configure(config.get("weather"), error);
			}

			void OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device) override
			{
				const auto normal = CompileTonemap(a_device, false);
				const auto fade = CompileTonemap(a_device, true);
				_grading = std::make_unique<post_processing::Grading>(a_device);
				try {
					_effects = std::make_unique<post_processing::SceneEffects>(a_device);
				} catch (const std::exception& e) {
					Log()->error("Using game bloom and exposure. {}", e.what());
				}
				try {
					_camera = std::make_unique<post_processing::Camera>(a_device, normal.get());
				} catch (const std::exception& e) {
					Log()->error("Camera and border unavailable. {}", e.what());
				}
				if (!engine::RegisterCinematicTonemap(*this, engine::TonemapMode::kPostProcessing, normal.get(), fade.get(), &BindTonemap, nullptr,
						{ .skipDof = &SkipGameDof, .bindDof = &BindDof }))
					throw std::runtime_error("Could not register the Post Processing tonemap shaders.");
				Log()->info("Registered normal and fade tonemaps with a 64 x 64 x 64 grading LUT.");
			}

			void OnEnabledChanged(bool enabled) noexcept override
			{
				if (!enabled)
					RequestFov(0);
			}

			void OnRuntimeQuarantined(std::string_view, std::string_view) noexcept override { RequestFov(0); }

			void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override
			{
				if (!IsInjectionOperational() || !IsEnabled()) {
					RequestFov(0);
					return;
				}
				const auto& s = _scenes.Resolve(_live.Get());
				const auto output = render::GetRenderResolution().output;
				// FO4 resolves upscaling before the cinematic draw, so the vignette uses the output dimensions.
				const float aspect = output.IsValid() ? static_cast<float>(output.height) / static_cast<float>(output.width) : 1.0f;
				const auto state = render::GetFrameState();
				RequestFov(output.IsValid() && !state.mainOrLoading ? s.RequestedFov(1.f / aspect) : 0.f);
				_sceneEV = s.exposure_ev;
				const auto optics = post_processing::Camera::ReadOptics(s);
				_projection = optics.horizontalFov;
				_focalLength = optics.focalLengthMM;
				_pupil = optics.focalLengthMM / optics.fNumber;
				constexpr float halfDegrees = std::numbers::pi_v<float> / 360.f;
				_verticalFov = std::atan(std::tan(optics.horizontalFov * halfDegrees) * aspect) / halfDegrees;
				a_fo4.PostGrade = { std::exp2(s.exposure_ev), s.bloom_scale, s.contrast, s.pivot };
				a_fo4.PostOutput = { s.saturation, s.output_gamma, s.use_gt7 ? 1.0f : 0.0f, s.gameTintBlend };
				a_fo4.PostVignette = { optics.vignetteRatio, aspect / s.Anamorphism, s.vignette ? s.Power : 0.0f, 0.0f };
			}

			void DrawSettings() override
			{
				settings::SettingsEdit edit{ *this };
				const auto field = edit.Bind(_live);
				post_processing::DrawGrading(edit, _live, _grading.get());
				_scenes.DrawEditor(_live.Get());
				DrawImageSpace();
				const auto defaults = _live.DefaultSettings();
				auto& values = field.Values();
				const auto slider = [&](std::string_view label, float& value, float initial, settings::Range<float> range) {
					edit.Apply(ui::EditSetting({ label, { .label = label, .format = "%.2f" } }, value, initial, range));
				};
				if (const ui::Section section{ "post-meter", "Exposure" }; section) {
					static const dmui::ChoiceOption<unsigned> modes[]{
						{ 0, "Game and histogram", "Game" }, { 1, "Auto ISO", "AutoISO" }, { 2, "Manual ISO", "ManualISO" }
					};
					field.Choice(&Settings::camera_exposure, modes);
					if (values.camera_exposure) {
						if (!values.FollowGameCamera)
							field(&Settings::FNumber);
						field(&Settings::FrameRate);
						field(&Settings::ShutterAngleDeg, { .format = "%.0f degrees" });
						if (values.camera_exposure == 1) {
							field(&Settings::MinISO);
							field(&Settings::MaxISO);
							field(&Settings::ExposureCompensationEV, { .format = "%+.2f" });
						} else {
							field(&Settings::ISO);
						}
						dmui::ui::Text("Shutter speed  1/%.1f s", 360.f * values.FrameRate / values.ShutterAngleDeg);
						if (_effects) {
							const auto reading = _effects->Exposure(values.camera_exposure == 1);
							if (reading.mode != values.camera_exposure) {
								dmui::ui::Text("Waiting for the camera meter");
							} else {
								dmui::ui::Text("ISO %.0f, %.2f EV100, exposure gain %.6g", reading.iso, reading.ev100, reading.Gain());
								if (reading.limit < 0)
									dmui::ui::Text("Minimum ISO reached. Close the aperture or shorten the exposure.");
								else if (reading.limit > 0)
									dmui::ui::Text("Maximum ISO reached. Open the aperture or raise the ISO limit.");
							}
						}
					} else {
						field(&Settings::auto_exposure);
					}
					if (!values.camera_exposure && values.auto_exposure)
						field(&Settings::histogram_strength, { .format = "%.2f" });
					if (values.camera_exposure == 1 || (!values.camera_exposure && values.auto_exposure)) {
						slider("Meter width", values.AdaptArea[0], defaults.AdaptArea[0], { 0, 1 });
						slider("Meter height", values.AdaptArea[1], defaults.AdaptArea[1], { 0, 1 });
						if (values.camera_exposure && (!values.AdaptArea[0] || !values.AdaptArea[1]))
							dmui::ui::Text("Auto ISO uses the full frame when the meter area is empty.");
					}
					if (values.UsesHistogram()) {
						if (!values.camera_exposure)
							field(&Settings::ExposureCompensation, { .format = "%+.2f" });
						field(&Settings::PurkinjeStrength);
						if (values.PurkinjeStrength > 0) {
							field(&Settings::PurkinjeStartEV);
							field(&Settings::PurkinjeMaxEV);
						}
						field(&Settings::AdaptSpeed);
					}
					if (!values.camera_exposure && values.UsesHistogram()) {
						field(&Settings::TimeOfDayExposure);
						if (!values.TimeOfDayExposure) {
							slider("Exterior minimum EV100", values.AdaptationRange[0], defaults.AdaptationRange[0], { -10, 21 });
							slider("Exterior maximum EV100", values.AdaptationRange[1], defaults.AdaptationRange[1], { -10, 21 });
						}
						slider("Interior minimum EV100", values.InteriorAdaptationRange[0], defaults.InteriorAdaptationRange[0], { -10, 21 });
						slider("Interior maximum EV100", values.InteriorAdaptationRange[1], defaults.InteriorAdaptationRange[1], { -10, 21 });
					}
				}
				if (const ui::Section section{ "post-local", "Local exposure" }; section) {
					field(&Settings::local_exposure);
					if (values.local_exposure) {
						if (!values.UsesHistogram())
							field(&Settings::Exposure);
						field(&Settings::Strength);
						field(&Settings::HighlightContrast);
						field(&Settings::ShadowContrast);
						field(&Settings::DetailStrength);
						field(&Settings::BaseBlend);
						field(&Settings::BlurredLuminanceKernelSize, { .format = "%.1f%%" });
						field(&Settings::MiddleGreyBias, { .format = "%+.2f EV" });
						field(&Settings::HighlightThreshold, { .format = "%.2f EV" });
						field(&Settings::HighlightThresholdStrength);
						field(&Settings::ShadowThreshold, { .format = "%.2f EV" });
						field(&Settings::ShadowThresholdStrength);
					}
				}
				if (const ui::Section section{ "post-bloom", "Bloom" }; section) {
					field(&Settings::bloom_scale);
					field(&Settings::custom_bloom);
					if (values.custom_bloom) {
						field(&Settings::Threshold);
						field(&Settings::UpsampleRadius);
						field(&Settings::BlendFactor, { .format = "%.3f" });
						constexpr std::array labels{ "Level 1", "Level 2", "Level 3", "Level 4", "Level 5", "Level 6", "Level 7", "Level 8" };
						for (std::size_t i = 0; i < labels.size(); ++i)
							slider(labels[i], values.MipBlendFactor[i], defaults.MipBlendFactor[i], { 0, 1 });
					}
				}
				if (const ui::Section section{ "post-projection", "Fallout 4 camera" }; section) {
					field(&Settings::FollowGameCamera);
					if (values.FollowGameCamera) {
						static const dmui::ChoiceOption<unsigned> gates[]{ { 0, "Horizontal", "Horizontal" }, { 1, "Vertical", "Vertical" } };
						static const dmui::ChoiceOption<unsigned> sizes[]{
							{ 0, "Full frame", "FullFrame" }, { 1, "Super 35", "Super35" }, { 2, "APS-C", "APSC" }, { 3, "Custom", "Custom" }
						};
						field.Choice(&Settings::FilmbackPreset, sizes);
						if (values.FilmbackPreset == 3) {
							field(&Settings::SensorWidthMM);
							field(&Settings::SensorHeightMM);
						}
						field.Choice(&Settings::GateFit, gates);
						field(&Settings::DriveWorldFOV);
						dmui::ui::Text("Focal length %.2f mm, entrance pupil %.2f mm", _focalLength.load(), _pupil.load());
						dmui::ui::Text("Field of view %.2f x %.2f degrees", _projection.load(), _verticalFov.load());
						if (values.DriveWorldFOV) {
							field(&Settings::focus_length_mm);
							const std::string_view status = FovStatus();
							dmui::ui::Text("World FOV request %s", status.data());
							if (status == "Overridden") {
								dmui::ui::Text("Requested %.2f degrees, game camera %.2f degrees", _requested.load(), _worldFov.load());
								dmui::ui::Text("The game or another mod changed the view. Change the focal length to apply a new angle.");
							}
						}
						field(&Settings::FNumber);
						field(&Settings::BokehBladeCount);
						field(&Settings::BokehBladeRoundness);
						field(&Settings::HighlightShapeRotationAngle);
						if (values.physical_glare && values.GlareIntensity > 0 && values.ApertureMode == 0 && values.BokehBladeCount > 10)
							dmui::ui::Text("Lens glare limits the shared aperture to ten blades.");
					}
				}
				if (const ui::Section section{ "post-imaging", "Physical lens" }; section) {
					field(&Settings::physical_lens);
					if (values.physical_lens) {
						static const dmui::ChoiceOption<unsigned> lenses[]{
							{ 0, "ARRI / Zeiss Master Prime 50 mm", "MasterPrime" },
							{ 1, "Sigma Art 50 mm", "Sigma" },
							{ 2, "Canon RF 85 mm", "Canon" },
							{ 3, "Leica Summilux 35 mm", "Summilux" },
							{ 4, "Sony / Zeiss Planar 50 mm", "Planar" },
							{ 5, "Canon RF 24-70 mm", "Zoom" }
						};
						field.Choice(&Settings::LensPreset, lenses);
						if (values.LensPreset == 5 && !values.FollowGameCamera)
							field(&Settings::ZoomPosition);
						if (!values.FollowGameCamera) {
							field(&Settings::LensFNumber);
							field(&Settings::LensBlades);
							field(&Settings::LensRotation);
						}
						field(&Settings::MaxSources);
						field(&Settings::LensIntensity);
						field(&Settings::LensThresholdEV);
						field(&Settings::ImageEffects);
						field(&Settings::Diffraction);
						field(&Settings::StarburstSize);
						field(&Settings::StarburstIntensity);
						field(&Settings::DirtOpacity);
						field(&Settings::DirtDensity);
						field(&Settings::DirtSize);
						field(&Settings::LensScratchLength);
						field(&Settings::ScratchSpread);
						field(&Settings::SurfaceScatter);
						field(&Settings::GhostDiffraction);
						field(&Settings::AlignmentVariation);
						field(&Settings::Coating);
						if (!values.FollowGameCamera)
							field(&Settings::FocusDistanceM);
					}
				}
				if (const ui::Section section{ "post-flare", "Lens flare" }; section) {
					field(&Settings::lens_flare);
					if (values.lens_flare) {
						field(&Settings::Intensity, { .format = "%.3f" });
						field(&Settings::FlareGhosts);
						field(&Settings::FlareThreshold);
						if (values.FlareThreshold) {
							field(&Settings::ThresholdEV, { .format = "%.3f" });
							field(&Settings::ThresholdRange, { .format = "%.3f" });
						}
						static const dmui::ChoiceOption<unsigned> modes[]{
							{ 0, "Fast", "Fast" }, { 1, "Quality", "Quality" }, { 2, "Ultra", "Ultra" }
						};
						field.Choice(&Settings::GhostModeInt, modes);
						if (values.GhostModeInt) {
							static const dmui::ChoiceOption<unsigned> sizes[]{ { 128, "128", "128" }, { 256, "256", "256" }, { 512, "512", "512" }, { 1024, "1024", "1024" } };
							field.Choice(&Settings::FlareResolution, sizes);
							field(&Settings::FlareKernelScale, { .format = "%.3f" });
							if (values.FollowGameCamera)
								dmui::ui::Text("The flare uses the camera aperture.");
							else {
								field(&Settings::FlareFStop);
								field(&Settings::FlareBlades);
								field(&Settings::FlareRotation);
							}
						} else {
							field(&Settings::FlareBlur);
							if (values.FlareBlur)
								field(&Settings::FlareBlurIterations);
						}
						field(&Settings::GhostStrength, { .format = "%.3f" });
						field(&Settings::GhostChromaShift, { .format = "%.3f" });
						field(&Settings::HaloStrength, { .format = "%.3f" });
						field(&Settings::HaloRadius, { .format = "%.3f" });
						field(&Settings::HaloWidth, { .format = "%.3f" });
						field(&Settings::HaloCompression, { .format = "%.3f" });
						field(&Settings::HaloChromaShift, { .format = "%.3f" });
						field(&Settings::GLocalMask);
						constexpr std::array colours{ "Flare red", "Flare green", "Flare blue" };
						for (std::size_t i = 0; i < colours.size(); ++i)
							slider(colours[i], values.Tint[i], defaults.Tint[i], { 0, 1 });
						constexpr std::array ghosts{ "Ghost 1", "Ghost 2", "Ghost 3", "Ghost 4", "Ghost 5", "Ghost 6", "Ghost 7", "Ghost 8" };
						for (std::size_t i = 0; i < ghosts.size(); ++i) {
							const auto bit = 1u << i;
							bool enabled = (values.GhostMask & bit) != 0;
							if (edit.Apply(ui::EditSetting({ ghosts[i], { .label = ghosts[i] } }, enabled, true)))
								values.GhostMask = enabled ? values.GhostMask | bit : values.GhostMask & ~bit;
							if (!enabled)
								continue;
							field(post_processing::kGhostColors[i]);
							slider(std::format("{} scale", ghosts[i]), values.ghost_scales[i], defaults.ghost_scales[i], { -15, 15 });
							if (values.GhostModeInt == 2)
								slider(std::format("{} kernel", ghosts[i]), values.ghost_kernels[i], 1.f, { .1f, 4.f });
						}
					}
				}
				if (const ui::Section section{ "post-camera", "Camera and borders" }; section) {
					field(&Settings::camera);
					if (values.camera) {
						field(&Settings::LensDistortion);
						if (!values.FollowGameCamera)
							field(&Settings::LensFOV);
						constexpr std::array channels{ "Red shift", "Green shift", "Blue shift" };
						for (std::size_t i = 0; i < channels.size(); ++i)
							slider(channels[i], values.ChromaticAberration[i], defaults.ChromaticAberration[i], { -5, 5 });
						field(&Settings::AberrationFalloff);
						field(&Settings::BlurRadius);
						field(&Settings::BlurStrength);
						field(&Settings::BlurFalloff);
						field(&Settings::GrainIntensity);
						field(&Settings::GrainSize);
						field(&Settings::GrainColor);
					}
					field(&Settings::border);
					if (values.border) {
						constexpr std::array colours{ "Border red", "Border green", "Border blue" };
						for (std::size_t i = 0; i < colours.size(); ++i)
							slider(colours[i], values.BorderColor[i], defaults.BorderColor[i], { 0, 1 });
						constexpr std::array edges{ "Top", "Bottom", "Left", "Right" };
						for (std::size_t i = 0; i < edges.size(); ++i)
							slider(edges[i], values.Scale[i], defaults.Scale[i], { 0, 0.5f });
						field(&Settings::DepthThreshold);
					}
				}
				if (const ui::Section section{ "post-focus", "Depth of field" }; section) {
					field(&Settings::depth_of_field);
					if (values.depth_of_field || (values.FollowGameCamera && values.physical_lens)) {
						field(&Settings::targetFocus);
						if (values.targetFocus) {
							field(&Settings::consoleSelection);
							if (!values.FollowGameCamera)
								field(&Settings::targetFocusFocalLength);
						} else
							field(&Settings::AutoFocus);
						if (values.AutoFocus && !values.targetFocus) {
							slider("Focus X", values.FocusCoord[0], defaults.FocusCoord[0], { 0, 1 });
							slider("Focus Y", values.FocusCoord[1], defaults.FocusCoord[1], { 0, 1 });
						} else
							field(&Settings::ManualFocusPlane);
						field(&Settings::TransitionSpeed);
						field(&Settings::focus_real_time);
						if (_effects) {
							if (const auto metres = _effects->FocusMetres(); metres > 0.f)
								dmui::ui::Text("Focus plane %.3f m", metres);
						}
					}
					if (values.depth_of_field) {
						if (!values.FollowGameCamera) {
							if (!values.targetFocus)
								field(&Settings::focus_length_mm);
							field(&Settings::SensorWidthMM);
							if (!values.camera_exposure)
								field(&Settings::FNumber);
						}
						field(&Settings::FarPlaneMaxBlur);
						field(&Settings::NearPlaneMaxBlur);
						field(&Settings::MaxNearCoCRadius);
						field(&Settings::MaxFarCoCRadius);
						field(&Settings::NearFarDistanceCompensation);
						field(&Settings::UseAdaptiveGather);
						if (values.UseAdaptiveGather) {
							static const dmui::ChoiceOption<unsigned> rings[]{ { 0, "Four rings", "Four" }, { 1, "Five rings", "Five" } };
							field.Choice(&Settings::GatherQuality, rings);
						} else
							field(&Settings::BlurQuality);
						field(&Settings::BokehBusyFactor);
						field(&Settings::HighlightBoost);
						field(&Settings::PostBlurSmoothing);
						field(&Settings::PetzvalStrength);
						if (!values.FollowGameCamera)
							field(&Settings::HighlightShapeRotationAngle);
						if (!values.FollowGameCamera) {
							static const dmui::ChoiceOption<unsigned> shapes[]{
								{ 0, "Procedural", "Procedural" }, { 1, "Heart", "Heart" }, { 2, "Hexagon", "Hexagon" },
								{ 3, "Colour fringe", "Fringe" }, { 4, "Soft hexagon", "Soft hexagon" },
								{ 5, "Star", "Star" }, { 6, "Square", "Square" }, { 7, "Custom image", "Custom" }
							};
							field.Choice(&Settings::HighlightShape, shapes);
							if (values.HighlightShape == 7)
								field(&Settings::BokehPath);
						}
						if (!values.FollowGameCamera && (values.HighlightShape == 0 || values.HighlightShape == 7)) {
							field(&Settings::BokehBladeCount);
							field(&Settings::BokehBladeRoundness);
						}
					}
				}
				if (const ui::Section section{ "post-glare", "Physical glare", ui::Collapsible{} }; section) {
					field(&Settings::physical_glare);
					if (values.physical_glare) {
						static const dmui::ChoiceOption<unsigned> modes[]{ { 0, "Lens", "Lens" }, { 1, "Pupil", "Pupil" } };
						static const dmui::ChoiceOption<unsigned> sizes[]{ { 128, "128", "128" }, { 256, "256", "256" }, { 512, "512", "512" }, { 1024, "1024", "1024" } };
						field(&Settings::GlareThresholdEV);
						field(&Settings::GlareIntensity);
						field.Choice(&Settings::FFTResolution, sizes);
						field.Choice(&Settings::ApertureMode, modes);
						field(&Settings::FresnelExponent);
						field(&Settings::ChromaticSpread);
						if (!values.FollowGameCamera || values.ApertureMode != 0)
							field(&Settings::FStop);
						field(&Settings::KernelScale);
						field(&Settings::PSFSharpness);
						field(&Settings::PSFNoiseFloor, { .format = "%.4f" });
						field(&Settings::PaddingRatio);
						if (values.ApertureMode == 0) {
							if (!values.FollowGameCamera) {
								field(&Settings::ApertureBlades);
								field(&Settings::ApertureRotation);
							}
							field(&Settings::SphericalAberration);
							field(&Settings::DustCount);
							field(&Settings::DustSize);
							field(&Settings::BladeRoughnessFreq);
							field(&Settings::BladeRoughnessAmp);
							field(&Settings::ScratchCount);
							field(&Settings::ScratchOpacity);
							field(&Settings::ScratchLength);
							field(&Settings::ScratchWidth);
						} else {
							field(&Settings::ScatterStrength);
							field(&Settings::EnableEyelashes);
							field(&Settings::EyelashCount);
							field(&Settings::EyelashLength);
							field(&Settings::EyelashCurvature);
							field(&Settings::ParticleCount);
							field(&Settings::ParticleSize);
							field(&Settings::GratingCount);
							field(&Settings::GratingStrength);
							field(&Settings::TearFilmStrength);
							field(&Settings::TearFilmSpeed);
							field(&Settings::TearFilmComplexity);
							field(&Settings::SutureBranches);
							field(&Settings::SutureStrength);
							field(&Settings::SutureWidth);
							field(&Settings::StarburstCount);
							field(&Settings::StarburstStrength);
							field(&Settings::StarburstIrregularity);
						}
					}
				}
				if (const ui::Section section{ "post-motion", "Motion blur" }; section) {
					field(&Settings::motion_blur);
					if (values.motion_blur) {
						field(&Settings::SampleCount);
						if (values.camera_exposure)
							dmui::ui::Text("Motion blur follows the shutter angle under Exposure.");
						else
							field(&Settings::cinematic_camera);
						if (!values.camera_exposure && values.cinematic_camera)
							field(&Settings::ShutterAngleDeg, { .format = "%.0f degrees" });
						else if (!values.camera_exposure) {
							static const dmui::ChoiceOption<unsigned> options[]{
								{ 0, "Very short", "VeryShort" }, { 1, "Short", "Short" }, { 2, "Medium", "Medium" }, { 3, "Long", "Long" }, { 4, "Very long", "VeryLong" }
							};
							field.Choice(&Settings::ScalePreset, options);
						}
					}
				}
				if (const ui::Section section{ "post-lens", "Lens" }; section) {
					field(&Settings::vignette);
					if (!values.FollowGameCamera)
						field(&Settings::FocalLength);
					field(&Settings::Anamorphism);
					field(&Settings::Power);
				}
			}

			using Buffer = post_processing::SceneEffects::Buffer;
			template <Buffer buffer>
			static FeatureDebugTexture Preview(const Feature& feature)
			{
				const auto& self = static_cast<const PostProcessing&>(feature);
				return self._effects && self.IsInjectionOperational() && self.IsEnabled() ? self._effects->Preview(buffer) : FeatureDebugTexture{};
			}

			std::span<const FeatureDebugView> GetDebugViews() const noexcept override
			{
				static constexpr std::array views{
					FeatureDebugView{ .id = "scene_log_luminance", .label = "Scene log luminance", .textureProvider = Preview<Buffer::Luminance> },
					FeatureDebugView{ .id = "bloom_threshold", .label = "Bloom threshold", .textureProvider = Preview<Buffer::BloomSource> },
					FeatureDebugView{ .id = "bloom_output", .label = "Bloom output", .textureProvider = Preview<Buffer::Bloom> },
					FeatureDebugView{ .id = "dof_coc", .label = "Circle of confusion", .textureProvider = Preview<Buffer::CoC> },
					FeatureDebugView{ .id = "dof_near", .label = "Near blur", .textureProvider = Preview<Buffer::NearField> },
					FeatureDebugView{ .id = "dof_far", .label = "Far blur", .textureProvider = Preview<Buffer::FarField> },
					FeatureDebugView{ .id = "dof_output", .label = "Depth of field output", .textureProvider = Preview<Buffer::DepthBlur> },
					FeatureDebugView{ .id = "flare_threshold", .label = "Flare threshold", .textureProvider = Preview<Buffer::FlareSource> },
					FeatureDebugView{ .id = "flare_blur", .label = "Fast flare blur", .textureProvider = Preview<Buffer::FlareBlur> },
					FeatureDebugView{ .id = "flare_fft", .label = "Last flare convolution", .textureProvider = Preview<Buffer::FlareFFT> },
					FeatureDebugView{ .id = "flare_output", .label = "Ghosts and halo", .textureProvider = Preview<Buffer::Reflections> },
					FeatureDebugView{ .id = "glare_packed", .label = "Packed glare", .textureProvider = Preview<Buffer::PackedGlare> },
					FeatureDebugView{ .id = "glare_output", .label = "Physical glare output", .textureProvider = Preview<Buffer::Glare> }
				};
				return views;
			}

			bool ProducesTelemetry() const override { return true; }
			void CollectTelemetry(telemetry::Sink& a_sink) const override
			{
				a_sink.Field("dof_bypass_draws", _focusDraws.load());
				a_sink.Field("dof_candidates", _candidates.load());
				a_sink.Field("game_dof_strength", double(_gameDepth.load()));
				a_sink.Field("game_bokeh", _gameBokeh.load());
				a_sink.Field("game_fade", double(_gameFade.load()));
				a_sink.Field("world_fov", double(_worldFov.load()));
				a_sink.Field("scene_ev", double(_sceneEV.load()));
				a_sink.Field("camera_fov", double(_projection.load()));
				a_sink.Field("vertical_fov", double(_verticalFov.load()));
				a_sink.Field("focal_length_mm", double(_focalLength.load()));
				a_sink.Field("entrance_pupil_mm", double(_pupil.load()));
				a_sink.Field("world_fov_request", double(_requested.load()));
				a_sink.Field("world_fov_status", FovStatus());
				a_sink.Field("operational", IsInjectionOperational());
				if (_grading)
					_grading->CollectTelemetry(a_sink);
				if (_effects)
					_effects->CollectTelemetry(a_sink);
			}

		private:
			const char* FovStatus() const noexcept
			{
				return post_processing::WorldFov::Status(_requested.load(), _writtenFov.load(), _worldFov.load());
			}

			void RequestFov(float angle) noexcept
			{
				// PlayerCamera belongs to the game thread. Only enqueue a change, never a per-frame rewrite.
				if (std::abs(_requested.load() - angle) < post_processing::WorldFov::tolerance)
					return;
				if (const auto* tasks = F4SE::GetTaskInterface()) {
					const float previous = _requested.exchange(angle);
					try {
						tasks->AddTask([this] {
							if (auto* camera = RE::PlayerCamera::GetSingleton()) {
								_world.Set(camera->worldFOV, _requested.load());
								_writtenFov = _world.applied;
							} else {
								_requested = 0;
								_writtenFov = 0;
							}
						});
					} catch (...) {
						_requested = previous;
					}
				}
			}

			static bool SkipGameDof() noexcept
			{
				auto* self = GetSingleton();
				++self->_candidates;
				return engine::CanOverrideGameDof(self->_focusFrame.load());
			}

			static void BindDof(ID3D11DeviceContext*) noexcept
			{
				auto* self = GetSingleton();
				if (++self->_focusDraws == 1)
					self->Log()->info("Bypassing the native depth-of-field composite blur.");
			}

			static void BindTonemap(ID3D11DeviceContext* a_context) noexcept
			{
				auto* self = GetSingleton();
				self->_focusFrame = UINT64_MAX;
				// A submission in this frame takes precedence over a skipped sample.
				auto& profiler = render::profiling::GetProfiler();
				profiler.MarkPassSkipped(post_processing::LensImaging::kPassName);
				profiler.MarkPassSkipped(post_processing::PhysicalGlare::kPassName);
				const auto* camera = RE::PlayerCamera::GetSingleton();
				self->_worldFov = camera ? camera->worldFOV : 0.f;
				if (const auto* manager = RE::ImageSpaceManager::GetSingleton()) {
					self->_gameDepth = manager->currentEOFData.modData.depthOfField.strength;
					self->_gameBokeh = manager->useBokehDepthOfField;
					self->_gameFade = manager->currentEOFData.modData.fadeAmount;
				}
				const auto& grade = self->_scenes.Resolve(self->_live.Get());
				self->_grading->Bind(a_context, grade);
				if (self->_effects) {
					try {
						const auto output = grade.camera && self->_camera ? render::GetRenderResolution().output : render::Extent{};
						if (self->_effects->Bind(a_context, grade, output))
							self->_focusFrame = render::GetFrameState().engineFrame;
					} catch (const std::exception& e) {
						self->Log()->error("Disabling custom bloom and exposure for this session. {}", e.what());
						self->_effects.reset();
					}
				}
				if (!self->_effects)
					post_processing::SceneEffects::UseGameInputs(a_context);
				if (self->_camera) {
					try {
						self->_camera->Bind(a_context, grade);
						return;
					} catch (const std::exception& e) {
						self->Log()->error("Disabling camera and border for this session. {}", e.what());
						self->_camera.reset();
						if (grade.camera && self->_effects) {
							try {
								self->_effects->RestoreTarget(a_context);
							} catch (const std::exception& upload) {
								self->Log()->error("Cannot restore native post processing constants. {}", upload.what());
								self->_focusFrame = UINT64_MAX;
								self->_effects.reset();
								post_processing::SceneEffects::UseGameInputs(a_context);
							}
						}
					}
				}
				post_processing::Camera::Bypass(a_context);
			}

			bool ValidateInjectionPrerequisites(std::string& a_error) override
			{
				return RequireSharedData(a_error, "the cinematic shader cannot read frame dimensions or grade settings");
			}

			std::atomic_uint64_t _focusFrame{ UINT64_MAX }, _focusDraws{};
			settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
			settings::LiveSettings<post_processing::kSchema> _live{ { .normalize = post_processing::Normalize } };
			post_processing::Scenes _scenes;
			post_processing::WorldFov _world;
			std::atomic<float> _verticalFov{}, _focalLength{}, _pupil{};
			std::atomic<float> _requested{}, _writtenFov{}, _sceneEV{}, _projection{}, _worldFov{}, _gameDepth{}, _gameFade{};
			std::atomic_uint64_t _candidates{};
			std::atomic_bool _gameBokeh{};
			std::unique_ptr<post_processing::Camera> _camera;
			std::unique_ptr<post_processing::Grading> _grading;
			std::unique_ptr<post_processing::SceneEffects> _effects;
		};

		AutoRegister<PostProcessing> registerPostProcessing;
	}
}
