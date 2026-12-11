#include "HairSpecular.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/GBufferViews.h"
#include "Render/SharedData.h"
#include "Telemetry/Telemetry.h"

namespace cs::features
{
	HairSpecular* HairSpecular::GetSingleton()
	{
		static HairSpecular instance;
		return &instance;
	}

	void HairSpecular::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [](cs::engine::ShaderReplacementRegistration& a_registration) {
				using Target = cs::engine::ShaderInjectionTarget;
				// The light passes read hair albedo through the host G-buffer views.
				if (a_registration.targetId == Target::kBsdfLight || a_registration.targetId == Target::kDfTiledLighting)
					a_registration.bind = &cs::engine::BindGBufferViews;
			}))
			FailLoad("Hair Specular shader contribution registration failed.");
	}

	void HairSpecular::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink.Field("operational", _injectionsOperational.load(std::memory_order_relaxed));
	}

	bool HairSpecular::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no hair settings");
	}

	void HairSpecular::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		if (!_injectionsOperational.load(std::memory_order_acquire))
			return;
		// FO4: only the Marschner model is ported; vanilla supplies Kajiya-Kay.
		a_feature.hairSpecularSettings = {
			.Enabled = 1u,
			.HairGlossiness = _settings.HairGlossiness,
			.SpecularMult = _settings.SpecularMult,
			.DiffuseMult = _settings.DiffuseMult,
			.EnableTangentShift = _settings.EnableTangentShift ? 1u : 0u,
			.PrimaryTangentShift = 0.0f,
			.SecondaryTangentShift = 0.0f,
			.HairSaturation = _settings.HairSaturation,
			.SpecularIndirectMult = _settings.SpecularIndirectMult,
			.DiffuseIndirectMult = _settings.DiffuseIndirectMult,
			.BaseColorMult = _settings.BaseColorMult,
			.Transmission = _settings.Transmission,
			.EnableSelfShadow = _settings.EnableSelfShadow ? 1u : 0u,
			.SelfShadowStrength = _settings.SelfShadowStrength,
			.SelfShadowExponent = _settings.SelfShadowExponent,
			.SelfShadowScale = _settings.SelfShadowScale,
			.HairMode = 1u
		};
	}

	void HairSpecular::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "hair-shading", "Shading" }; section) {
			field(&Settings::HairGlossiness, { .format = "%.0f" });
			field(&Settings::SpecularMult, { .format = "%.2f" });
			field(&Settings::DiffuseMult, { .format = "%.2f" });
			field(&Settings::SpecularIndirectMult, { .format = "%.2f" });
			field(&Settings::DiffuseIndirectMult, { .format = "%.2f" });
			field(&Settings::BaseColorMult, { .format = "%.2f" });
			field(&Settings::HairSaturation, { .format = "%.2f" });
			field(&Settings::Transmission, { .format = "%.2f" });
		}
		if (const ui::Section section{ "hair-tangent-shift", "Tangent Shift" }; section)
			field(&Settings::EnableTangentShift);
		if (const ui::Section section{ "hair-self-shadow", "Self Shadow" }; section) {
			field(&Settings::EnableSelfShadow);
			field(&Settings::SelfShadowStrength, { .format = "%.2f" });
			field(&Settings::SelfShadowExponent, { .format = "%.2f" });
			field(&Settings::SelfShadowScale, { .format = "%.2f" });
		}
	}

	namespace
	{
		cs::AutoRegister<HairSpecular> _autoRegister;
	}
}
