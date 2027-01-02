#pragma once

#include "Menu/SettingsEdit.h"
#include "Render/Raytracing/ClientSettings.h"
#include "Render/Raytracing/Runtime.h"

namespace cs::render::raytracing
{
	// Draws the ClientSettings part of a feature page.
	template <class Schema, class Settings>
	class ClientSettingsUI
	{
	public:
		explicit ClientSettingsUI(const settings::SchemaEdit<Schema, Settings>& a_field) noexcept :
			_field(a_field) {}

		static void DrawStatus()
		{
			const auto& runtime = Runtime::Get();
			if (!runtime.IsReady())
				ui::Text(runtime.Status(), { .tone = ui::Tone::kError, .wrap = true });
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
					ui::Text(blocker, { .tone = ui::Tone::kWarning, .wrap = true });
			}
			Row(&ClientSettings::Grass);
		}

		[[nodiscard]] cert::Denoiser DraftDenoiser() const
		{
			const auto& runtime = Runtime::Get();
			return EffectiveDenoiser(_field.Values().Denoiser, !runtime.IsReady() || !runtime.RayReconstructionBlocker());
		}

		void DrawNRD() const
		{
			const auto denoiser = DraftDenoiser();
			if (denoiser == cert::Denoiser::kNRDReblur) {
				if (const ui::Section section{ "raytracing-nrd-reblur", { .title = "NRD Reblur", .count = 17, .collapsible = true, .collapsed = true } }; section) {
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
				if (const ui::Section section{ "raytracing-nrd-relax", { .title = "NRD Relax", .count = 25, .collapsible = true, .collapsed = true } }; section) {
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
			if (const ui::Section section{ "raytracing-lighting", { .title = "Lighting" } }; section) {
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
			if (const ui::Section section{ "raytracing-sharc", { .title = "SHaRC" } }; section) {
				Row(&ClientSettings::SHaRC);
				if (_field.Values().SHaRC) {
					Row(&ClientSettings::SHaRCSceneScale, "%.2f");
					Row(&ClientSettings::SHaRCAccumFrames);
					Row(&ClientSettings::SHaRCStaleFrames);
					Row(&ClientSettings::SHaRCRadianceScale, "%.0f");
				}
			}
		}

		void DrawBackend() const
		{
			Row(&ClientSettings::ShaderExecutionReordering);
			if (Runtime::Get().CanConfigureRenderer(Settings::kMode))
				Row(&ClientSettings::UseRayQuery);
			else
				ui::Text("Path Tracing controls Use Ray Query and Validation Layer for both features.", { .wrap = true });
		}

		void DrawDiagnostics() const
		{
			Choice(&ClientSettings::Timings);
			if (Runtime::Get().CanConfigureRenderer(Settings::kMode))
				Row(&ClientSettings::ValidationLayer);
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
