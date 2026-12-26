#include "SceneEffects.h"

#include "Render/Annotation.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"

#include <format>

namespace cs::features::post_processing
{
	SceneEffects::LocalExposure::LocalExposure(ID3D11Device* a_device)
	{
		constexpr auto file = L"Data\\Shaders\\PostProcessing\\LocalExposure\\localexposure.cs.hlsl";
		setup = Compile(a_device, file, "CSSetupLogLuminance", "LocalExposure/Setup");
		downsample = Compile(a_device, file, "CSDownsampleLogLuminance", "LocalExposure/Downsample");
		horizontal = Compile(a_device, file, "CSBlurHorizontal", "LocalExposure/BlurHorizontal");
		vertical = Compile(a_device, file, "CSBlurVertical", "LocalExposure/BlurVertical");
		grid = Compile(a_device, file, "CSBuildLuminanceGrid", "LocalExposure/Grid");
		constants.Create("PostProcessing/LocalExposure");

		D3D11_SAMPLER_DESC desc{};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		desc.AddressU = desc.AddressV = D3D11_TEXTURE_ADDRESS_MIRROR;
		desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		DX::ThrowIfFailed(a_device->CreateSamplerState(&desc, mirror.put()));
	}

	void SceneEffects::LocalExposure::Resize(ID3D11DeviceContext* a_context, UINT a_width, UINT a_height)
	{
		// FO4 allocates only the mip levels consumed by the blur. Separate SRVs keep
		// the source level out of the UAV binding for the next dispatch.
		levels = {};
		blurMip = render::MipChainLength(a_width, a_height, kBlurMip + 1) - 1;
		for (UINT i = 0; i <= blurMip; ++i)
			levels[i] = render::CreateComputeTexture(std::max(1u, a_width >> i), std::max(1u, a_height >> i), DXGI_FORMAT_R16_FLOAT, std::format("LocalExposure/Log{}", i));

		const auto& blur = levels[blurMip]->desc;
		temp = render::CreateComputeTexture(blur.Width, blur.Height, DXGI_FORMAT_R16_FLOAT, "LocalExposure/Temp");
		blurred = render::CreateComputeTexture(blur.Width, blur.Height, DXGI_FORMAT_R16_FLOAT, "LocalExposure/Blurred");

		winrt::com_ptr<ID3D11Device> device;
		a_context->GetDevice(device.put());
		const D3D11_TEXTURE3D_DESC desc{
			.Width = (a_width + kTile - 1) / kTile,
			.Height = (a_height + kTile - 1) / kTile,
			.Depth = kDepth,
			.MipLevels = 1,
			.Format = DXGI_FORMAT_R32G32_FLOAT,
			.Usage = D3D11_USAGE_DEFAULT,
			.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS
		};
		moments = std::make_unique<buffer::Texture3D>(device.get(), desc, true);
		moments->SetName("LocalExposure/Grid");
	}

	void SceneEffects::LocalExposure::Draw(ID3D11DeviceContext* a_context, render::ComputePasses& a_passes, ID3D11ShaderResourceView* a_scene, const Settings& a_settings, UINT a_width, UINT a_height)
	{
		hasBase = false;
		if (a_settings.Strength <= 0.0f) {
			// The cinematic shader uses the input width to enable manual exposure.
			constants.Update({ .manualExposure = a_settings.Exposure, .inputWidth = a_width, .inputHeight = a_height });
			return;
		}

		const render::annotation::ScopedEvent event{ "PostProcessing::LocalExposure" };
		if (!levels[0] || levels[0]->desc.Width != a_width || levels[0]->desc.Height != a_height)
			Resize(a_context, a_width, a_height);
		const auto& blur = blurred->desc;
		const Constants data{
			.manualExposure = a_settings.Exposure,
			.strength = a_settings.Strength,
			.highlightContrast = a_settings.HighlightContrast,
			.shadowContrast = a_settings.ShadowContrast,
			.detailStrength = a_settings.DetailStrength,
			.baseBlend = a_settings.BaseBlend,
			.blurRadius = std::min(blur.Width * a_settings.BlurredLuminanceKernelSize * 0.005f, 64.0f),
			.middleGreyBias = a_settings.MiddleGreyBias,
			.highlightThreshold = a_settings.HighlightThreshold,
			.shadowThreshold = a_settings.ShadowThreshold,
			.highlightThresholdStrength = a_settings.HighlightThresholdStrength,
			.shadowThresholdStrength = a_settings.ShadowThresholdStrength,
			.inputWidth = a_width,
			.inputHeight = a_height,
			.blurredWidth = blur.Width,
			.blurredHeight = blur.Height,
			.logLuminanceMin = -13.0f,
			.logLuminanceMax = 18.0f
		};
		auto* buffer = constants.Update(data);
		a_context->CSSetConstantBuffers(1, 1, &buffer);
		ID3D11SamplerState* samplers[]{ render::GetLinearClampSampler(), mirror.get() };
		a_context->CSSetSamplers(0, 2, samplers);

		a_passes.Run(setup.get(), { a_scene }, { levels[0]->uav.get() }, a_width, a_height, 8, "PostProcessing::LocalExposure::Setup");
		for (UINT i = 1; i <= blurMip; ++i) {
			const auto& dest = *levels[i];
			a_passes.Run(downsample.get(), { nullptr, levels[i - 1]->srv.get() }, { dest.uav.get() }, dest.desc.Width, dest.desc.Height, 8, "PostProcessing::LocalExposure::Pyramid");
		}
		a_passes.Run(horizontal.get(), { nullptr, levels[blurMip]->srv.get() }, { temp->uav.get() }, blur.Width, blur.Height, 8, "PostProcessing::LocalExposure::BlurHorizontal");
		a_passes.Run(vertical.get(), { nullptr, temp->srv.get() }, { blurred->uav.get() }, blur.Width, blur.Height, 8, "PostProcessing::LocalExposure::BlurVertical");
		a_passes.Run(grid.get(), { nullptr, levels[0]->srv.get() }, { nullptr, moments->uav.get() }, a_width, a_height, kTile, "PostProcessing::LocalExposure::Grid");
		hasBase = true;
	}

	void SceneEffects::BindLocal(ID3D11DeviceContext* a_context, const LocalExposure* a_local)
	{
		ID3D11ShaderResourceView* views[3]{};
		ID3D11Buffer* constants = nullptr;
		if (a_local) {
			constants = a_local->constants.CB();
			if (a_local->hasBase) {
				views[0] = a_local->levels[0]->srv.get();
				views[1] = a_local->moments->srv.get();
				views[2] = a_local->blurred->srv.get();
			}
		}
		engine::BindInjectionShaderResources(a_context, render::kLocalExposureSlot, 3, views);
		engine::BindInjectionConstantBuffers(a_context, render::kLocalExposureConstantsSlot, 1, &constants);
	}

	FeatureDebugTexture SceneEffects::LogLuminance() const
	{
		if (!_localReady || !_local || !_local->hasBase)
			return { .unavailableText = "Local exposure is inactive." };
		return { .texture = _local->levels[0]->srv.get(), .width = _width, .height = _height };
	}
}
