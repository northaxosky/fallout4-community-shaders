#include "Skin.h"
#include "Render/SharedDataLayout.h"

#include <DearModdingUI/Client.h>

#include <cstring>
#include <exception>

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBindings.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameState.h"
#include "Render/GBufferViews.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/PrepassLane.h"
#include "Render/PrepassTechnique.h"
#include "Render/RaceKeywords.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/DDSTexture.h"

#include "RE/A/Actor.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSTimer.h"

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

		// The draws that compile the skin model; DFPrepass.hlsl's FO4_SKIN.
		bool IsSkinDraw(std::uint32_t a_technique) noexcept
		{
			using namespace cs::engine::prepass_technique;
			return (a_technique & (kFace | kSkinTint)) != 0 && (a_technique & (kBlend | kDismembermentMeatCuff)) == 0;
		}

		render::SkinData PackSettings(const skin::Settings& a_settings)
		{
			// Upstream's MakeData layout; the unported values stay zero.
			return {
				.skinParams = { a_settings.Roughness, a_settings.SecondaryRoughness, a_settings.SpecularTextureMultiplier, 1.0f },
				.skinParams2 = { a_settings.SecondarySpecularStrength, a_settings.ExtraSkinWetness, a_settings.Reflectance, a_settings.BaseColorMultiplier },
				.skinDetailParams = { a_settings.DetailTiling * a_settings.BodyTilingMultiplier, a_settings.BodyTilingMultiplier, a_settings.DetailStrength, a_settings.DetailEnabled ? 1.0f : 0.0f },
				.sssParams = { a_settings.Transmission, a_settings.TransmissionDepth, a_settings.SSSAmount, a_settings.TransmissionEnabled ? 1.0f : 0.0f },
				.fuzzParams = { a_settings.Fuzz, a_settings.FuzzRoughness, a_settings.FuzzF0, a_settings.ExtraEdgeRoughness },
				.physicalParams = { a_settings.PhysicalMainRoughnessMultiplier, a_settings.PhysicalSecondRoughnessMultiplier, a_settings.PhysicalSpecularStrength, a_settings.WetResponse },
				.wetParams = { a_settings.WetParams[0], a_settings.WetParams[1], a_settings.WetParams[2], a_settings.WetParams[3] }
			};
		}
	}

	Skin::Skin() :
		_library(&PackSettings, _settings)
	{}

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
					a_registration.bind = [this](ID3D11DeviceContext* a_context) { BindPrepass(a_context); };
			})) {
			FailLoad("Advanced Skin shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassDrawFlag::kFaceOnlySkin, &IsFaceOnlySkin))
			FailLoad("Advanced Skin draw classifier could not register.");
		else if (!cs::engine::RegisterPrepassActorClassifier(*this, &Skin::ActorSlot) || !cs::render::RegisterPreSwap(*this, [this] { UpdateCharacters(); }))
			FailLoad("Advanced Skin actor wetness could not register.");
		const auto active = [this] { return HasMaterials(); };
		if (!cs::engine::RegisterPrepassRecordClassifier(*this, { .classify = &Skin::ClassifyRecord }) || !cs::engine::RegisterPrepassRecordTarget(*this, active) ||
			!cs::engine::RegisterPrepassAuxChannel(*this, cs::engine::PrepassAuxChannel::kMaterialAO, active))
			FailLoad("Advanced Skin material files could not register.");
	}

	std::uint16_t Skin::ActorSlot(cs::engine::PrepassDrawContext& a_draw) noexcept
	{
		// The actor search walks the parents; statics are never skinned.
		const auto* property = a_draw.LightingProperty();
		if (!property || !property->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kSkinned))
			return 0;
		const auto* actor = a_draw.Actor();
		return actor ? GetSingleton()->_actorWetness.Slot(actor->GetFormID()) : std::uint16_t{};
	}

	cs::engine::PrepassRecord Skin::ClassifyRecord(cs::engine::PrepassDrawContext& a_draw) noexcept
	{
		if (!IsSkinDraw(a_draw.pass->passEnum) || !a_draw.HasExtraTargets())
			return {};
		cs::engine::PrepassRecord record{ .neverBake = true };
		auto* geometry = a_draw.pass->GetGeometry();
		const auto* property = a_draw.LightingProperty();
		auto* self = GetSingleton();
		if (!self->IsEnabled() || a_draw.path == cs::engine::PrepassBakePath::kCommandBuffer || !geometry || !property)
			return record;
		// The surface cache keeps the textures alive.
		const auto material = self->_surfaces.Lookup(*geometry, *property, (a_draw.pass->passEnum & cs::engine::prepass_technique::kFace) != 0);
		record.layers[0].id = material.id;
		if (material.textures) {
			for (std::size_t i = 0; i < skin::kTextureCount; ++i)
				record.layers[0].textures[i] = material.textures->loaded[i].get();
		}
		return record;
	}

	bool Skin::HasMaterials() const noexcept
	{
		return IsEnabled() && IsInjectionOperational() && _library.Records().Count() != 0;
	}

	void Skin::UpdateCharacters()
	{
		if (!IsEnabled()) {
			_surfaces.Clear();
			return;
		}
		const auto frame = cs::render::GetFrameState();
		if (frame.mainOrLoading)
			return;
		// Menus that pause the game can still show and change a face.
		_surfaces.Update(_library);
		if (frame.paused)
			return;
		const auto* timer = RE::BSTimer::GetSingleton();
		_actorWetness.Update(_settings, timer ? timer->delta : 0.0f);
	}

	void Skin::GameReset()
	{
		_actorWetness.Reset();
		_surfaces.Clear();
	}

	void Skin::Prepass()
	{
		auto* context = cs::engine::GetImmediateContext();
		if (!IsEnabled() || !context)
			return;
		_actorWetness.Upload(context);
		UploadMaterials(context);
		// The light passes and Subsurface Scattering read the rows too.
		auto* rows = _library.Rows().SRV();
		for (const auto stage : { cs::engine::ShaderStage::kPixel, cs::engine::ShaderStage::kCompute })
			cs::engine::BindFrameShaderResources(context, stage, cs::render::kSkinMaterialsSlot.first, 1, &rows);
	}

	void Skin::UploadMaterials(ID3D11DeviceContext* a_context)
	{
		// Every row carries the common settings that its file leaves unset.
		if (const auto common = GetSharedSettings(); std::memcmp(&common, &_uploadedCommon, sizeof(common)) != 0) {
			_uploadedCommon = common;
			_library.Rows().MarkAll();
		}
		_library.Rows().Upload(a_context);
	}

	void Skin::OnDataLoaded()
	{
		if (const auto missing = g_faceOnlySkinRaces.Resolve(); !missing.empty())
			Log()->warn("{} keyword is unavailable; super mutant and synth faces take the full rain film", missing);
		// A target names a record, so its plugin must be loaded.
		_library.Reload();
	}

	void Skin::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		try {
			_actorWetness.Create();
			_library.Rows().Create("Skin/Materials", PrepassRecordId::SkinLast - PrepassRecordId::SkinFirst + 1);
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
			Log()->error("Skin prepass resources unavailable: {}", e.what());
		}
	}

	void Skin::BindPrepass(ID3D11DeviceContext* a_context)
	{
		// Menus show new faces while the world, and so Prepass, is paused.
		UploadMaterials(a_context);
		if (cs::engine::ActiveShaderInjectionVariantBinds(cs::engine::ShaderInjectionTarget::kDeferredPrepass, cs::render::kSkinActorWetnessSlot)) {
			auto* rows = _actorWetness.SRV();
			cs::engine::BindInjectionShaderResources(a_context, cs::render::kSkinActorWetnessSlot.first, 1, &rows);
		}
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
		a_sink.Field("actor_slots", _actorWetness.SlotsUsed()).Field("wet_actors", _actorWetness.WetActors());
		a_sink.Field("materials", _library.Records().Count()).Field("materials_rejected", _library.Rejected()).Field("characters", _library.Characters().Count()).Field("surfaces", _surfaces.Count());
	}

	bool Skin::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!_detailNormal || !_detailSampler || !_actorWetness.SRV() || !_library.Rows().SRV()) {
			a_error = "the skin prepass resources are unavailable";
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
		return PackSettings(_settings);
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
			field(&Settings::PhysicalMainRoughnessMultiplier, { .format = "%.2f" });
			field(&Settings::PhysicalSecondRoughnessMultiplier, { .format = "%.2f" });
			field(&Settings::PhysicalSpecularStrength, { .format = "%.2f" });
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
			field(&Settings::TransmissionEnabled);
			field(&Settings::Transmission, { .format = "%.2f" });
			field(&Settings::TransmissionDepth, { .format = "%.2f" });
			field(&Settings::WetResponse, { .format = "%.2f" });
			field(&Settings::ExtraSkinWetness, { .format = "%.2f" });
			field(&Settings::WetFadeTime, { .format = "%.1f s" });
			field(&Settings::StartSweat, { .format = "%.2f" });
			field(&Settings::FullSweat, { .format = "%.2f" });
			// One schema array edited as four sliders.
			const Settings defaults = _live.DefaultSettings();
			const auto wetParam = [&](std::size_t a_index, const ui::FieldSpec& a_spec, float a_maximum) {
				edit.Apply(ui::EditSetting(a_spec, field.Values().WetParams[a_index], defaults.WetParams[a_index], settings::Range{ 0.0f, a_maximum }));
			};
			wetParam(0, { "WetNoiseScale", { .label = "Wetness Perlin Noise Scale", .help = "Droplets per texture width; higher makes them smaller.", .format = "%.1f" } }, 1024.0f);
			wetParam(1, { "WetNoiseLacunarity", { .label = "Wetness Perlin Noise Lacunarity", .help = "Scale of each finer noise layer against the one before.", .format = "%.2f" } }, 2.0f);
			wetParam(2, { "WetNoisePersistence", { .label = "Wetness Perlin Noise Persistence", .help = "Strength of each noise layer against the one before.", .format = "%.2f" } }, 20.0f);
			wetParam(3, { "WetNormalScale", { .label = "Wetness Normal Scale", .help = "How far droplets stand out from the skin.", .format = "%.2f" } }, 20.0f);
		}
		_editor.Draw(_library, _surfaces, _settings);
	}

	namespace
	{
		cs::AutoRegister<Skin> _autoRegister;
	}
}
