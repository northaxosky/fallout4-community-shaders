#include "ExtendedMaterials.h"
#include "Render/SharedDataLayout.h"

#include <string>

#include "Menu/SettingsEdit.h"
#include "Menu/UI.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/ObjectLOD.h"
#include "Render/OverlayShape.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/PrepassLane.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"

#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSRenderPass.h"
#include "RE/N/NiRTTI.h"

namespace cs::features
{
	namespace
	{
		// Height lives in the _s alpha, so only formats that store alpha can carry it.
		[[nodiscard]] bool HasAlphaChannel(DXGI_FORMAT a_format) noexcept
		{
			switch (a_format) {
			case DXGI_FORMAT_BC2_UNORM:
			case DXGI_FORMAT_BC2_UNORM_SRGB:
			case DXGI_FORMAT_BC3_UNORM:
			case DXGI_FORMAT_BC3_UNORM_SRGB:
			case DXGI_FORMAT_BC7_UNORM:
			case DXGI_FORMAT_BC7_UNORM_SRGB:
			case DXGI_FORMAT_R8G8B8A8_UNORM:
			case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
			case DXGI_FORMAT_B8G8R8A8_UNORM:
			case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
				return true;
			default:
				return false;
			}
		}

		[[nodiscard]] bool HasAlphaChannel(ID3D11ShaderResourceView* a_view) noexcept
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			a_view->GetDesc(&desc);
			return HasAlphaChannel(desc.Format);
		}

		// FO4: the _s format stands in for the parallax flag; no LOD or overlays.
		bool IsParallaxEligible(cs::engine::PrepassDrawContext& a_draw) noexcept
		{
			auto* pass = a_draw.pass;
			if (a_draw.InObjectLOD() || cs::engine::IsOverlayShape(pass))
				return false;
			const auto* property = a_draw.LightingProperty();
			const auto* material = property ? static_cast<const RE::BSLightingShaderMaterialBase*>(property->material) : nullptr;
			return material && HasAlphaChannel(cs::engine::GetTextureFormat(material->smoothnessSpecMaskTexture.get()));
		}
	}

	ExtendedMaterials* ExtendedMaterials::GetSingleton()
	{
		static ExtendedMaterials instance;
		return &instance;
	}

	bool ExtendedMaterials::ShadowsActive() const noexcept
	{
		return _injectionsOperational.load(std::memory_order_acquire) && IsEnabled() && _settings.EnableShadows &&
		       (Lighting().complexParallax.value_or(_settings.EnableParallax) || _settings.EnableTerrain);
	}

	void ExtendedMaterials::Load()
	{
		const auto configure = [this](cs::engine::ShaderReplacementRegistration& a_registration) {
			if (a_registration.targetId == cs::engine::ShaderInjectionTarget::kDeferredPrepass)
				a_registration.bind = [this](ID3D11DeviceContext* a_context) { BindPrepassHeightPyramid(a_context); };
		};
		if (!cs::engine::RegisterFeatureShaderBindings(*this, configure)) {
			FailLoad("Extended Materials shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterPrepassAuxChannel(*this, cs::engine::PrepassAuxChannel::kParallaxShadow, [this] { return ShadowsActive(); })) {
			FailLoad("Extended Materials parallax shadows need the prepass target.");
			return;
		}
		if (!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassDrawFlag::kExtendedMaterials, &IsParallaxEligible)) {
			FailLoad("Extended Materials prepass draw classifier installation failed.");
			return;
		}
	}

	void ExtendedMaterials::OnD3D11Ready(IDXGIAdapter*, ID3D11Device*)
	{
		_heightPyramids.CompileShaders();
	}

	void ExtendedMaterials::BindHeightPyramid(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_height, std::uint32_t a_channel)
	{
		if (!_settings.EnableParallax || !_injectionsOperational.load(std::memory_order_acquire))
			return;
		auto* pyramid = _heightPyramids.Acquire(a_context, a_height, a_channel);
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kHeightPyramidSlot, 1, &pyramid);
	}

	void ExtendedMaterials::BindPrepassHeightPyramid(ID3D11DeviceContext* a_context)
	{
		if (!_settings.EnableParallax)
			return;
		if (!cs::engine::ActiveShaderInjectionVariantBinds(cs::engine::ShaderInjectionTarget::kDeferredPrepass, cs::render::kHeightPyramidSlot))
			return;
		constexpr UINT kMaterialSlot = 2;
		constexpr std::uint32_t kMaterialHeightChannel = 3;
		// A PBR draw marches its displacement map; its _s slot holds RMAOS.
		const auto record = cs::engine::GetPrepassDrawRecord();
		winrt::com_ptr<ID3D11ShaderResourceView> height;
		if (record.id != 0)
			height.copy_from(record.displacement);
		else
			// Texture streaming replaces the view, so each draw reads the one it bound.
			a_context->PSGetShaderResources(kMaterialSlot, 1, height.put());
		if (height && (record.id != 0 || HasAlphaChannel(height.get())))
			BindHeightPyramid(a_context, height.get(), record.id != 0 ? 0 : kMaterialHeightChannel);
	}

	void ExtendedMaterials::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed))
			.Field("height_pyramids_allocated", _heightPyramids.Allocated())
			.Field("height_pyramid_builds", _heightPyramids.Builds());
		cs::engine::WritePrepassLaneTelemetry(a_sink, cs::engine::PrepassDrawFlag::kExtendedMaterials, "eligible");
	}

	bool ExtendedMaterials::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no Extended Materials settings");
	}

	void ExtendedMaterials::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		if (!_injectionsOperational.load(std::memory_order_acquire))
			return;
		auto& data = a_feature.extendedMaterialSettings;
		data.EnableParallax = Lighting().complexParallax.value_or(_settings.EnableParallax) ? 1u : 0u;
		data.EnableTerrainParallax = _settings.EnableTerrain ? 1u : 0u;
		data.EnableHeightBlending = _settings.EnableHeightBlending ? 1u : 0u;
		data.EnableShadows = _settings.EnableShadows ? 1u : 0u;
		data.EnableParallaxWarpingFix = _settings.EnableParallaxWarpingFix ? 1u : 0u;
	}

	void ExtendedMaterials::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "extended-materials-parallax", { .title = "Parallax" } }; section) {
			field(&Settings::EnableParallax);
			field(&Settings::EnableTerrain);
			field(&Settings::EnableHeightBlending);
			field(&Settings::EnableParallaxWarpingFix);
		}
		if (const ui::Section section{ "extended-materials-shadows", { .title = "Approximate Soft Shadows" } }; section)
			field(&Settings::EnableShadows);
	}

	namespace
	{
		cs::AutoRegister<ExtendedMaterials> _autoRegister;
	}
}
