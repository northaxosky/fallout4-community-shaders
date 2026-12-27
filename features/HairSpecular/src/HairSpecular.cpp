#include "HairSpecular.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>
#include <DirectXTex.h>

#include <exception>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/GBufferViews.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"

namespace cs::features
{
	namespace
	{
		constexpr const wchar_t* kTangentShiftPath = L"Data\\Shaders\\Hair\\TangentShift.dds";
	}

	HairSpecular* HairSpecular::GetSingleton()
	{
		static HairSpecular instance;
		return &instance;
	}

	void HairSpecular::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [this](cs::engine::ShaderReplacementRegistration& a_registration) {
				using Target = cs::engine::ShaderInjectionTarget;
				// Light and composite passes read hair through the host G-buffer views.
				if (a_registration.targetId != Target::kDeferredPrepass)
					a_registration.bind = &cs::engine::BindGBufferViews;
				else
					a_registration.bind = [this](ID3D11DeviceContext* a_context) { BindTangentShift(a_context); };
			}))
			FailLoad("Hair Specular shader contribution registration failed.");
	}

	void HairSpecular::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		try {
			DirectX::ScratchImage image;
			DX::ThrowIfFailed(DirectX::LoadFromDDSFile(kTangentShiftPath, DirectX::DDS_FLAGS_NONE, nullptr, image));
			DX::ThrowIfFailed(DirectX::CreateShaderResourceView(a_device, image.GetImages(), image.GetImageCount(),
				image.GetMetadata(), _tangentShift.put()));
			cs::render::annotation::SetName(_tangentShift.get(), "HairSpecular/TangentShift.SRV");
		} catch (const std::exception& e) {
			_tangentShift = nullptr;
			Log()->error("Hair tangent shift texture unavailable: {}", e.what());
		}
	}

	void HairSpecular::BindTangentShift(ID3D11DeviceContext* a_context) const
	{
		constexpr auto kTarget = cs::engine::ShaderInjectionTarget::kDeferredPrepass;
		// Only opaque hair stores a strand direction.
		if (!cs::engine::ActiveShaderInjectionVariantHasDefine(kTarget, "HAIR") ||
			cs::engine::ActiveShaderInjectionVariantHasDefine(kTarget, "BLEND"))
			return;
		auto* view = _tangentShift.get();
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kHairTangentShiftSlot.first, 1, &view);
	}

	void HairSpecular::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink.Field("operational", _injectionsOperational.load(std::memory_order_relaxed));
	}

	bool HairSpecular::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!_tangentShift) {
			a_error = "the tangent shift texture is unavailable";
			return false;
		}
		return RequireSharedData(a_error, "b6 carries no hair settings");
	}

	void HairSpecular::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		if (_injectionsOperational.load(std::memory_order_acquire))
			a_feature.hairSpecularSettings = GetSharedSettings();
	}

	render::HairSpecularSettings HairSpecular::GetSharedSettings() const noexcept
	{
		// FO4: only the Marschner model is ported; vanilla supplies Kajiya-Kay.
		return {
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
