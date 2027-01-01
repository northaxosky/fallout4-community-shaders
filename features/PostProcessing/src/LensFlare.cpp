#include "SceneEffects.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/SharedData.h"

#include <cmath>

namespace cs::features::post_processing
{
	SceneEffects::Flare::Flare(ID3D11Device* a_device)
	{
		constexpr auto file = L"Data\\Shaders\\FO4\\PostProcessing\\LensFlare\\lensflare.cs.hlsl";
		threshold = Compile(a_device, file, "CSThreshold", "LensFlare/Threshold");
		ghosts = Compile(a_device, file, "CSGhostHalo", "LensFlare/GhostHalo");
		down = Compile(a_device, file, "CSFlareDown", "LensFlare/Down");
		up = Compile(a_device, file, "CSFlareUp", "LensFlare/Up");
		constants.Create("PostProcessing/LensFlare");
		D3D11_SAMPLER_DESC desc{};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		DX::ThrowIfFailed(a_device->CreateSamplerState(&desc, border.put()));
	}

	ID3D11ShaderResourceView* SceneEffects::Flare::Draw(ID3D11DeviceContext* a_context, render::ComputePasses& a_passes,
		ID3D11ShaderResourceView* a_scene, const Settings& s, const CameraOptics& camera, UINT a_width, UINT a_height)
	{
		const render::annotation::ScopedEvent event{ "PostProcessing::LensFlare" };
		const UINT halfW = std::max(a_width / 2, 1u);
		const UINT halfH = std::max(a_height / 2, 1u);
		if (!bright || bright->desc.Width != halfW || bright->desc.Height != halfH) {
			constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
			bright = render::CreateComputeTexture(halfW, halfH, format, "LensFlare/Threshold");
			reflections = render::CreateComputeTexture(halfW, halfH, format, "LensFlare/GhostHalo");
			temp.reset();
		}

		auto data = FlareParameters::From(s, camera, a_width, a_height);
		ID3D11SamplerState* samplers[]{ render::GetLinearClampSampler(), border.get() };
		a_context->CSSetSamplers(0, 2, samplers);
		const auto pass = [&](ID3D11ComputeShader* shader, ID3D11ShaderResourceView* input, UINT width, UINT height,
							  buffer::Texture2D& output, std::string_view name) {
			data.inputWidth = static_cast<float>(width);
			data.inputHeight = static_cast<float>(height);
			data.outputWidth = static_cast<float>(output.desc.Width);
			data.outputHeight = static_cast<float>(output.desc.Height);
			auto* cb = constants.Update(data);
			a_context->CSSetConstantBuffers(1, 1, &cb);
			a_passes.Run(shader, { input }, { output.uav.get() }, output.desc.Width, output.desc.Height, 8, name);
		};
		pass(threshold.get(), a_scene, a_width, a_height, *bright, "LensFlare::Threshold");
		groups = 0;
		blurred = false;
		if (!s.FlareGhosts) {
			constexpr float black[4]{};
			a_context->ClearUnorderedAccessViewFloat(reflections->uav.get(), black);
			convolution.reset();
			temp.reset();
			return reflections->srv.get();
		}
		if (s.GhostModeInt && rejected != s.FlareResolution) {
			temp.reset();
			try {
				const render::annotation::ScopedEvent fft{ "LensFlare::Convolution" };
				if (!convolution || resolution != s.FlareResolution) {
					winrt::com_ptr<ID3D11Device> device;
					a_context->GetDevice(device.put());
					convolution.reset();
					convolution = std::make_unique<FlareConvolution>(device.get(), s.FlareResolution);
					resolution = s.FlareResolution;
				}
				groups = convolution->Draw(a_context, bright->srv.get(), reflections->uav.get(), data, s.GhostModeInt == 2);
				return reflections->srv.get();
			} catch (const std::exception& e) {
				rejected = s.FlareResolution;
				cs::log::Get("cs.feature.postprocessing")->warn("Using Fast lens flare at FFT size {}. {}", rejected, e.what());
			}
		}
		convolution.reset();
		pass(ghosts.get(), bright->srv.get(), halfW, halfH, *reflections, "LensFlare::GhostHalo");
		if (s.FlareBlur && s.FlareBlurIterations) {
			if (!temp)
				temp = render::CreateComputeTexture(std::max(a_width / 4, 1u), std::max(a_height / 4, 1u), DXGI_FORMAT_R16G16B16A16_FLOAT, "LensFlare/Blur");
			for (unsigned i = 0; i < s.FlareBlurIterations; ++i) {
				pass(down.get(), reflections->srv.get(), halfW, halfH, *temp, "LensFlare::Down");
				pass(up.get(), temp->srv.get(), temp->desc.Width, temp->desc.Height, *reflections, "LensFlare::Up");
			}
			blurred = true;
		}
		return reflections->srv.get();
	}
}
