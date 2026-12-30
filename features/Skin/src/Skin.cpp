#include "Skin.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>

#include <exception>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/GBufferViews.h"
#include "Render/PrepassLane.h"
#include "Render/PrepassTechnique.h"
#include "Render/RaceKeywords.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/DDSTexture.h"

namespace cs::features
{
	namespace
	{
		constexpr const wchar_t* kDetailNormalPath = L"Data\\Shaders\\Skin\\skin_detail_n.dds";

		// FO4: these races have a face material but no skin flag on the body.
		constinit cs::engine::RaceKeywords g_faceOnlySkinRaces{ std::array<std::string_view, 2>{ "ActorTypeSuperMutant", "ActorTypeSynth" } };

		bool IsFaceOnlySkin(cs::engine::PrepassDrawContext& a_draw) noexcept
		{
			if (!g_faceOnlySkinRaces.Resolved() || !a_draw.pass || !(a_draw.pass->passEnum & cs::engine::prepass_technique::kFace))
				return false;
			const auto* race = a_draw.Race();
			return race && g_faceOnlySkinRaces.HasAny(*race);
		}
	}

	Skin* Skin::GetSingleton()
	{
		static Skin instance;
		return &instance;
	}

	void Skin::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [this](cs::engine::ShaderReplacementRegistration& a_registration) {
				using Target = cs::engine::ShaderInjectionTarget;
				// Light and composite passes read skin through the host G-buffer views.
				if (a_registration.targetId != Target::kDeferredPrepass)
					a_registration.bind = &cs::engine::BindGBufferViews;
				else
					a_registration.bind = [this](ID3D11DeviceContext* a_context) { BindDetailNormal(a_context); };
			})) {
			FailLoad("Advanced Skin shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassDrawFlag::kFaceOnlySkin, &IsFaceOnlySkin))
			FailLoad("Advanced Skin draw classifier could not register.");
	}

	void Skin::OnDataLoaded()
	{
		if (const auto missing = g_faceOnlySkinRaces.Resolve(); !missing.empty())
			Log()->warn("{} keyword is unavailable; super mutant and synth faces take the full rain film", missing);
	}

	void Skin::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		try {
			_detailNormal = cs::util::LoadDDSTexture(a_device, kDetailNormalPath, "Skin/DetailNormal.SRV");
			// Pores tile, but a skin material may clamp its own textures.
			D3D11_SAMPLER_DESC sampler{};
			sampler.Filter = D3D11_FILTER_ANISOTROPIC;
			sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
			sampler.MaxAnisotropy = 16;
			sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
			sampler.MaxLOD = D3D11_FLOAT32_MAX;
			DX::ThrowIfFailed(a_device->CreateSamplerState(&sampler, _detailSampler.put()));
			cs::render::annotation::SetName(_detailSampler.get(), "Skin/DetailNormal.Sampler");
		} catch (const std::exception& e) {
			_detailNormal = nullptr;
			_detailSampler = nullptr;
			Log()->error("Skin detail normal unavailable: {}", e.what());
		}
	}

	void Skin::BindDetailNormal(ID3D11DeviceContext* a_context) const
	{
		if (!cs::engine::ActiveShaderInjectionVariantBinds(cs::engine::ShaderInjectionTarget::kDeferredPrepass, cs::render::kSkinDetailNormalSlot))
			return;
		auto* view = _detailNormal.get();
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kSkinDetailNormalSlot.first, 1, &view);
		auto* sampler = _detailSampler.get();
		cs::engine::BindInjectionSamplers(a_context, cs::render::kSkinDetailSamplerSlot.first, 1, &sampler);
	}

	void Skin::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink.Field("operational", _injectionsOperational.load(std::memory_order_relaxed));
		cs::engine::WritePrepassLaneTelemetry(a_sink, cs::engine::PrepassDrawFlag::kFaceOnlySkin, "face_only");
	}

	bool Skin::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!_detailNormal || !_detailSampler) {
			a_error = "the skin detail normal is unavailable";
			return false;
		}
		return RequireSharedData(a_error, "b6 carries no skin settings");
	}

	void Skin::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		if (_injectionsOperational.load(std::memory_order_acquire))
			a_feature.skinData = GetSharedSettings();
	}

	render::SkinData Skin::GetSharedSettings() const noexcept
	{
		// Upstream's MakeData layout; the unported values stay zero.
		return {
			.skinParams = { _settings.Roughness, _settings.SecondaryRoughness, _settings.SpecularTextureMultiplier, 1.0f },
			.skinParams2 = { _settings.SecondarySpecularStrength, 0.0f, _settings.Reflectance, _settings.BaseColorMultiplier },
			.skinDetailParams = { _settings.DetailTiling * _settings.BodyTilingMultiplier, _settings.BodyTilingMultiplier, _settings.DetailStrength, _settings.DetailEnabled ? 1.0f : 0.0f },
			.sssParams = { 0.0f, 0.0f, _settings.SSSAmount, 0.0f },
			.fuzzParams = { _settings.Fuzz, _settings.FuzzRoughness, _settings.FuzzF0, _settings.ExtraEdgeRoughness },
			.physicalParams = { 0.0f, 0.0f, 0.0f, _settings.WetResponse },
			.wetParams = {}
		};
	}

	void Skin::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "skin-surface", "Surface" }; section) {
			field(&Settings::Roughness, { .format = "%.2f" });
			field(&Settings::SecondaryRoughness, { .format = "%.2f" });
			field(&Settings::SpecularTextureMultiplier, { .format = "%.2f" });
			field(&Settings::SecondarySpecularStrength, { .format = "%.2f" });
			field(&Settings::Reflectance, { .format = "%.4f" });
			field(&Settings::ExtraEdgeRoughness, { .format = "%.2f" });
			field(&Settings::BaseColorMultiplier, { .format = "%.2f" });
		}
		if (const ui::Section section{ "skin-fuzz", "Fuzz" }; section) {
			field(&Settings::Fuzz, { .format = "%.2f" });
			field(&Settings::FuzzRoughness, { .format = "%.2f" });
			field(&Settings::FuzzF0, { .format = "%.3f" });
		}
		if (const ui::Section section{ "skin-detail", "Detail" }; section) {
			field(&Settings::DetailEnabled);
			field(&Settings::DetailStrength, { .format = "%.2f" });
			field(&Settings::DetailTiling, { .format = "%.1f" });
			field(&Settings::BodyTilingMultiplier, { .format = "%.1f" });
		}
		if (const ui::Section section{ "skin-response", "Scattering and Wetness" }; section) {
			field(&Settings::SSSAmount, { .format = "%.2f" });
			field(&Settings::WetResponse, { .format = "%.2f" });
		}
	}

	namespace
	{
		cs::AutoRegister<Skin> _autoRegister;
	}
}
