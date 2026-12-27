#pragma once

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Raytracing/ClientSettings.h"
#include "Render/Raytracing/Runtime.h"

#include <DearModdingUI/Client.h>

#include <string>

namespace cs::render::raytracing
{
	// Draws the ClientSettings part of a feature page.
	template <class Schema, class Settings>
	class ClientSettingsUI
	{
	public:
		explicit ClientSettingsUI(const settings::SchemaEdit<Schema, Settings>& a_field) noexcept :
			_field(a_field) {}

		// a_failure: why the feature itself stopped, empty while it runs.
		static void DrawStatus(const std::string& a_failure)
		{
			const auto& runtime = Runtime::Get();
			if (!runtime.IsReady() || !a_failure.empty())
				dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "%s", (a_failure.empty() ? runtime.Status() : a_failure).c_str());
		}

		// Rows for the feature's own General section.
		void DrawGeneral() const
		{
			Row(&ClientSettings::Bounces);
			Row(&ClientSettings::SamplesPerPixel);
			Choice(&ClientSettings::RussianRoulette);
			Choice(&ClientSettings::Denoiser);
			const auto& runtime = Runtime::Get();
			if (_field.Values().Denoiser == cert::Denoiser::kDLSSRR && runtime.IsReady()) {
				if (const char* blocker = runtime.RayReconstructionBlocker())
					dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusWarning), "%s", blocker);
			}
			Row(&ClientSettings::Grass);
		}

		// Only the active NRD denoiser's rows, which includes Reblur standing in for Ray Reconstruction.
		void DrawNRD() const
		{
			const auto& runtime = Runtime::Get();
			const auto denoiser = _field.Values().Denoiser;
			const bool fallback = denoiser == cert::Denoiser::kDLSSRR && runtime.IsReady() && runtime.RayReconstructionBlocker();
			if (denoiser == cert::Denoiser::kNRDReblur || fallback) {
				if (const ui::Section section{ "raytracing-nrd-reblur", "NRD Reblur", ui::Collapsible{ .count = 17 } }; section) {
					Row(&ClientSettings::ReblurMaxFrames);
					Row(&ClientSettings::ReblurMaxFastFrames);
					Row(&ClientSettings::ReblurMaxStabilizedFrames);
					Row(&ClientSettings::ReblurMinBlurRadius, "%.1f");
					Row(&ClientSettings::ReblurMaxBlurRadius, "%.0f");
					Row(&ClientSettings::ReblurPlaneDistance, "%.3f");
					Row(&ClientSettings::ReblurFireflySuppressor, "%.2f");
					Row(&ClientSettings::ReblurPrepassMotionOnly);
					DrawNRDShared();
				}
			} else if (denoiser == cert::Denoiser::kNRDRelax) {
				if (const ui::Section section{ "raytracing-nrd-relax", "NRD Relax", ui::Collapsible{ .count = 25 } }; section) {
					Row(&ClientSettings::RelaxDiffuseSeconds, "%.2f");
					Row(&ClientSettings::RelaxSpecularSeconds, "%.2f");
					Row(&ClientSettings::RelaxDiffusePhiLuminance, "%.2f");
					Row(&ClientSettings::RelaxSpecularPhiLuminance, "%.2f");
					Row(&ClientSettings::RelaxAtrousIterations);
					Row(&ClientSettings::RelaxSpecularVarianceBoost, "%.2f");
					Row(&ClientSettings::RelaxSpecularLobeSlack, "%.2f");
					Row(&ClientSettings::RelaxDepthThreshold, "%.4f");
					Row(&ClientSettings::RelaxRoughnessEdgeStopping);
					Row(&ClientSettings::RelaxLuminanceRelaxation, "%.2f");
					Row(&ClientSettings::RelaxNormalRelaxation, "%.2f");
					Row(&ClientSettings::RelaxRoughnessRelaxation, "%.2f");
					Row(&ClientSettings::RelaxAntilagAcceleration, "%.2f");
					Row(&ClientSettings::RelaxAntilagSpatialSigma, "%.2f");
					Row(&ClientSettings::RelaxAntilagTemporalSigma, "%.2f");
					Row(&ClientSettings::RelaxAntilagReset, "%.2f");
					DrawNRDShared();
				}
			}
		}

		void DrawLighting() const
		{
			if (const ui::Section section{ "raytracing-lighting", "Lighting" }; section) {
				Row(&ClientSettings::Directional, "%.2f");
				Row(&ClientSettings::Point, "%.2f");
				Row(&ClientSettings::Emissive, "%.2f");
				Row(&ClientSettings::Effect, "%.2f");
				Row(&ClientSettings::Sky, "%.2f");
				Row(&ClientSettings::LodDimmer);
			}
		}

		// Rows for the feature's own Material section.
		void DrawMaterial() const
		{
			Row(&ClientSettings::RoughnessMin, "%.2f");
			Row(&ClientSettings::RoughnessMax, "%.2f");
			Row(&ClientSettings::MetalnessMin, "%.2f");
			Row(&ClientSettings::MetalnessMax, "%.2f");
		}

		void DrawSHaRC() const
		{
			if (const ui::Section section{ "raytracing-sharc", "SHaRC" }; section) {
				Row(&ClientSettings::SHaRC);
				if (_field.Values().SHaRC) {
					Row(&ClientSettings::SHaRCSceneScale, "%.2f");
					Row(&ClientSettings::SHaRCAccumFrames);
					Row(&ClientSettings::SHaRCStaleFrames);
					Row(&ClientSettings::SHaRCRadianceScale, "%.0f");
				}
			}
		}

		// Rows for the feature's own Advanced section.
		void DrawWater() const { Row(&ClientSettings::WaterAbsorptionScale, "%.2f"); }
		void DrawBackend() const
		{
			Row(&ClientSettings::ShaderExecutionReordering);
			Row(&ClientSettings::UseRayQuery);
		}

		void DrawDiagnostics() const
		{
			if (const ui::Section section{ "raytracing-debug", "Debug" }; section) {
				Choice(&ClientSettings::Timings);
				Row(&ClientSettings::ValidationLayer);
			}
		}

	private:
		void DrawNRDShared() const
		{
			Row(&ClientSettings::NRDHistoryFixFrames);
			Row(&ClientSettings::NRDHistoryFixStride);
			Row(&ClientSettings::NRDFastHistoryClamping, "%.2f");
			Row(&ClientSettings::NRDDiffusePrepassBlur, "%.0f");
			Row(&ClientSettings::NRDSpecularPrepassBlur, "%.0f");
			Row(&ClientSettings::NRDMinHitDistanceWeight, "%.3f");
			Row(&ClientSettings::NRDLobeAngleFraction, "%.2f");
			Row(&ClientSettings::NRDRoughnessFraction, "%.2f");
			Row(&ClientSettings::NRDAntiFirefly);
		}

		template <class T>
		void Row(T ClientSettings::* a_member) const
		{
			_field(static_cast<T Settings::*>(a_member));
		}
		template <class T>
		void Row(T ClientSettings::* a_member, const char* a_format) const
		{
			_field(static_cast<T Settings::*>(a_member), { .format = a_format });
		}
		template <class T>
		void Choice(T ClientSettings::* a_member) const
		{
			_field.Choice(static_cast<T Settings::*>(a_member));
		}

		const settings::SchemaEdit<Schema, Settings>& _field;
	};
}
