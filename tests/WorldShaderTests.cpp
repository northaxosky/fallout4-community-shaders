#include "Render/ForwardDraw.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderTestCache.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using Microsoft::WRL::ComPtr;
	using Pixel = std::array<float, 4>;
	namespace render = cs::render;
	namespace forward = cs::render::forward_draw;

	void Check(HRESULT result)
	{
		if (FAILED(result))
			throw std::runtime_error("D3D11 WARP error " + std::to_string(result));
	}

	struct WorldInputs
	{
		Pixel color{ 1, 1, 1, 1 };
		Pixel position{ 0, 0, 1, 0 };
		float u = .5f, v = .5f, fade = 1;
		std::uint32_t mode = 0;
	};
	static_assert(sizeof(WorldInputs) == 48);

	class WorldFixture
	{
	public:
		explicit WorldFixture(const std::filesystem::path& root) :
			shaderRoot(root)
		{
			Check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
			context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			const D3D11_VIEWPORT viewport{ 0, 0, 1, 1, 0, 1 };
			context->RSSetViewports(1, &viewport);
			D3D11_TEXTURE2D_DESC desc{ 1, 1, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
			Check(device->CreateTexture2D(&desc, nullptr, &target));
			Check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv));
			desc.BindFlags = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			desc.Usage = D3D11_USAGE_STAGING;
			Check(device->CreateTexture2D(&desc, nullptr, &staging));
			D3D11_SAMPLER_DESC sampler{};
			sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
			sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
			ComPtr<ID3D11SamplerState> point;
			Check(device->CreateSamplerState(&sampler, &point));
			for (UINT slot = 0; slot < 3; ++slot)
				context->PSSetSamplers(slot, 1, point.GetAddressOf());
			context->PSSetSamplers(4, 1, point.GetAddressOf());
			context->PSSetSamplers(render::kLinearClampSamplerSlot.first, 1, point.GetAddressOf());

			render::FrameDataCB camera{};
			DirectX::XMStoreFloat4x4(&camera.CameraViewInverse, DirectX::XMMatrixIdentity());
			Constants(render::kFrameDataSlot, camera);
			// Both clip-space W rows are identity for the static sky motion target.
			std::array<Pixel, 41> perFrame{};
			perFrame[34][3] = perFrame[40][3] = 1;
			Constants(12, perFrame);
			frame.BufferDim = { 1, 1, 1, 1 };
		}

		void Texture(UINT slot, Pixel texel, bool cube = false)
		{
			const D3D11_TEXTURE2D_DESC desc{ 1, 1, 1, cube ? 6u : 1u, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 },
				D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, cube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0u };
			std::array<D3D11_SUBRESOURCE_DATA, 6> data{};
			data.fill({ texel.data(), sizeof(texel) });
			ComPtr<ID3D11Texture2D> texture;
			ComPtr<ID3D11ShaderResourceView> view;
			Check(device->CreateTexture2D(&desc, data.data(), &texture));
			D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
			srv.Format = desc.Format;
			srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
			srv.TextureCube.MipLevels = 1;
			Check(device->CreateShaderResourceView(texture.Get(), cube ? &srv : nullptr, &view));
			context->PSSetShaderResources(slot, 1, view.GetAddressOf());
		}

		void BindVolume(std::initializer_list<const char*> flags)
		{
			render::FrameDataCB camera{};
			DirectX::XMStoreFloat4x4(&camera.CameraViewInverse, DirectX::XMMatrixIdentity());
			DirectX::XMStoreFloat4x4(&camera.CameraProjInverse, DirectX::XMMatrixScaling(1, 1, 1024));
			camera.CameraPosAdjust.z = 256;
			camera.DynamicResolutionParams1 = camera.DynamicResolutionParams2 = { 1, 1, 1, 1 };
			Constants(render::kFrameDataSlot, camera);
			Bind(flags, false, true);
		}

		void Bind(std::initializer_list<const char*> flags, bool sky = false, bool volume = false)
		{
			const auto fixture = std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "WorldLighting.hlsl";
			std::vector<std::pair<const char*, const char*>> defs;
			volumeBound = volume;
			if (volume) {
				for (auto flag : { "BSEFFECT_PS_SOURCE", "EFFECTS11_MATERIALS", "VC", "NORMALS", "TEXTURE",
				         "FALLOFF", "SOFT", "GRAYSCALE_TO_ALPHA" })
					defs.emplace_back(flag, "1");
			}
			for (auto flag : flags)
				defs.emplace_back(flag, "1");
			defs.emplace_back("VSHADER", "1");
			std::string error;
			const auto vs = cs::shader_test::CompileToBlob(fixture, defs, "vs_5_0", &error, shaderRoot);
			if (!vs)
				throw std::runtime_error("World probe VS " + error);
			ComPtr<ID3D11VertexShader> vertex;
			Check(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex));
			context->VSSetShader(vertex.Get(), nullptr, 0);

			defs.back().first = "PSHADER";
			defs.emplace_back("FO4CS_SUBSTRATE", "1");
			if (sky) {
				defs.emplace_back("BSSKY_PIXEL_SHADER", "1");
				defs.emplace_back("EFFECTS11_CLOUDS", "1");
			}
			const auto path = volume ? shaderRoot / "Effect.hlsl" : sky ? shaderRoot / "Sky.hlsl" : fixture;
			const auto ps = cs::shader_test::CompileToBlob(path, defs, "ps_5_0", &error, shaderRoot);
			if (!ps)
				throw std::runtime_error("World probe PS " + error);
			ComPtr<ID3D11PixelShader> pixel;
			Check(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &pixel));
			context->PSSetShader(pixel.Get(), nullptr, 0);
		}

		void Expect(const char* label, Pixel expected)
		{
			Constants(0, input);
			if (volumeBound) {
				Constants(1, material);
				Constants(2, geometry);
			} else {
				Constants(2, technique);
			}
			Constants(render::kSharedDataSlot, frame);
			Constants(render::kFeatureDataSlot, features);
			Constants(render::kFO4SharedDataSlot, host);
			Constants(render::kForwardDrawSlot.first, draw);
			constexpr Pixel clear{ -4, -4, -4, -4 };
			context->ClearRenderTargetView(rtv.Get(), clear.data());
			context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
			context->Draw(3, 0);
			context->OMSetRenderTargets(0, nullptr, nullptr);
			context->CopyResource(staging.Get(), target.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			Pixel actual{};
			std::memcpy(actual.data(), mapped.pData, sizeof(actual));
			context->Unmap(staging.Get(), 0);
			for (std::size_t i = 0; i < expected.size(); ++i)
				if (!std::isfinite(actual[i]) || std::abs(actual[i] - expected[i]) > .0002f)
					throw std::runtime_error(std::string(label) + " channel " + std::to_string(i) + " expected " +
											 std::to_string(expected[i]) + " got " + std::to_string(actual[i]));
			++samples;
		}

		WorldInputs input;
		Pixel technique{};
		std::array<Pixel, 3> material{};
		std::array<Pixel, 15> geometry{};
		render::SharedDataCB frame{};
		render::SharedFeatureDataCB features{};
		render::FO4SharedDataCB host{};
		forward::ForwardDrawCB draw{};
		int samples = 0;

	private:
		template <class T>
		void Constants(UINT slot, const T& value)
		{
			static_assert(sizeof(T) % 16 == 0);
			const D3D11_BUFFER_DESC desc{ sizeof(T), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
			const D3D11_SUBRESOURCE_DATA data{ &value };
			ComPtr<ID3D11Buffer> cb;
			Check(device->CreateBuffer(&desc, &data, &cb));
			context->PSSetConstantBuffers(slot, 1, cb.GetAddressOf());
			if (slot == 0)
				context->VSSetConstantBuffers(slot, 1, cb.GetAddressOf());
		}

		bool volumeBound = false;
		std::filesystem::path shaderRoot;
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> context;
		ComPtr<ID3D11Texture2D> target, staging;
		ComPtr<ID3D11RenderTargetView> rtv;
	};

	void CheckLighting(WorldFixture& test)
	{
		test.Bind({});
		test.host.PresetLight = { 2, 1, 1.5f, 1 };
		test.host.PresetAmbient = .75f;
		test.host.DirectionalAmbient[0].w = 1;
		test.input.color = { 1, .5f, 0, 1 };
		test.Expect("Point light disabled", test.input.color);
		test.input.mode = 1;
		test.input.position = { 0, -1, 0 };
		test.Expect("Ambient disabled", test.input.color);
		test.host.PresetFog.x = 2;
		test.input.mode = 4;
		test.input.position = { .75f, 0, 0, .5f };
		test.input.color = {};
		test.Expect("Fog disabled", { .5f, .5f, .25f, .375f });

		test.Bind({ "EFFECTS11_ENVIRONMENT" });
		test.host = {};
		test.input = {};
		test.input.color = { -.25f, .5f, 2, 1 };
		test.Expect("Point light signed identity", test.input.color);
		test.host.PresetLight = { 2, 1, 1.5f, 1 };
		test.input.color = { 1, .5f, 0, 1 };
		test.Expect("Point curve then desaturation then intensity", { .625f, .625f, .625f, 1 });
		test.host.PresetLight.x = 0;
		test.input.color = {};
		test.Expect("Zero point light survives zero power", { 0, 0, 0, 1 });
		test.input.color = { 1, 0, 0, 1 };
		test.Expect("Zero point power", { 1.5f, 1.5f, 1.5f, 1 });

		test.host.PresetAmbient = .75f;
		test.host.DirectionalAmbient[0].w = 1;
		test.input.mode = 1;
		test.input.position = { 0, 0, 1 };
		test.Expect("Ambient zenith", { .75f, 0, 0, 1 });
		test.input.position = { .8660254f, -.5f, 0 };
		test.Expect("Ambient partial negative Y", { .625f, .0625f, .0625f, 1 });
		test.input.position = { 0, -1, 0 };
		test.Expect("Ambient negative Y", { .25f, .25f, .25f, 1 });
		test.input.mode = 3;
		test.Expect("Reflected weather gradient intensity", { .75f, 0, 0, 1 });
		test.input.mode = 2;
		test.input.color = { .5f, .5f, .5f, 1 };
		test.Expect("Separated ambient with albedo", { .125f, .125f, .125f, 1 });
		test.host.PresetAmbient = 0;
		test.host.PresetSkyTop = { 1, .5f, 0, 0 };
		test.host.PresetSkyBottom = { 0, .25f, .5f, 0 };
		test.Expect("Sky alone in separated ambient", { .25f, .1875f, .125f, 1 });
		test.input.mode = 1;
		test.input.position = { 0, 0, 1 };
		test.Expect("Sky radiance independent of weather intensity", { 1, .5f, 0, 1 });
		test.input.position = { 0, 0, -1 };
		test.Expect("Lower sky hemisphere", { 0, .25f, .5f, 1 });
		test.input.mode = 5;
		test.host.PresetSpecular = 1.5f;
		test.host.PresetPower = 16;
		test.Expect("Specular amount and exponent", { .75f, .75f, .75f, .25f });
	}

	void CheckFog(WorldFixture& test)
	{
		test.host = {};
		test.input = {};
		test.input.mode = 4;
		test.input.color = { 1, 0, 0, 0 };
		test.input.position = { .25f, 0, 0, 0 };
		test.Expect("Fog near plane", { 0, 0, .25f, 0 });
		test.input.position[0] = .2575f;
		test.Expect("Fog near escape", { .0075f, 0, .25f, .00375f });
		test.input.position[0] = .75f;
		test.Expect("Fog low midpoint", { .5f, 0, .25f, .5f });
		test.input.position[3] = 1;
		test.Expect("Fog high midpoint", { .5f, 1, .25f, .25f });
		test.input.position = { 2, 0, 0, 2 };
		test.Expect("Fog clamped distance and height", { 1, 1, .25f, .5f });
		test.input.position = { .375f, 0, 0, .25f };
		test.host.PresetFog.x = 2;
		test.Expect("Fog amount preserves ramp offset", { .5f, .25f, .25f, .4375f });
		test.host.PresetFog = { 1, 1, 2, 1 };
		test.Expect("Fog distance fade", { .5f, .25f, .25f, .4375f });
		test.input.position[0] = .75f;
		test.host.PresetFog = { 1, 2, 1, 2 };
		test.Expect("Fog power and vertical fade", { .25f, .5f, .25f, .1875f });
		test.host.PresetFog.y = 1;
		test.host.PresetFogColor = { .5f, 2, 1, 0 };
		test.Expect("Fog low and high colour", { .625f, 1, .3125f, .375f });
		test.host.PresetFogColor = { 1, 1, 2, 1 };
		test.host.PresetFogSun = { 1, .5f, .25f, 0 };
		test.input.color[3] = 1;
		test.Expect("Fog forward glare", { 2.f / 3, 1.f / 3, 1.f / 6, .375f });
		test.input.position = {};
		test.Expect("Fog zero distance", { 0, 0, .25f, 0 });
		test.host.PresetFog.y = 0;
		test.Expect("Fog zero distance and power", { 1, 0, .25f, 0 });
		test.input.fade = 0;
		test.Expect("Fog zero glare exponent", { 2.f / 3, 1.f / 3, 1.f / 6, 0 });
	}

	void CheckVignette(WorldFixture& test)
	{
		test.host = {};
		test.input = {};
		test.input.mode = 6;
		const auto lens = [&](const char* label, float u, float v, float expected) {
			test.input.u = u;
			test.input.v = v;
			test.Expect(label, { expected, expected, expected, expected });
		};
		lens("Vignette disabled", 0, 0, 1);
		test.host.PostVignette = { .5f, .5f, 2, 0 };
		lens("Vignette centre", .5f, .5f, 1);
		lens("Vignette left", 0, .5f, .5f);
		lens("Vignette right", 1, .5f, .5f);
		lens("Vignette top", .5f, 0, .8f);
		lens("Vignette bottom", .5f, 1, .8f);
		lens("Vignette corner", 1, 1, 4.f / 9);
		test.host.PostVignette.x = 0;
		lens("Vignette zero focal length", .5f, .5f, 1);
		lens("Vignette minimum focal length", .5001f, .5f, .5f);
	}

	void CheckSun(WorldFixture& test)
	{
		test.Bind({ "TEX" }, true);
		test.input = {};
		test.host = {};
		test.frame.SunDirection = { 0, 0, 1, 0 };
		test.frame.DirLightColor = { 1, 1, 1, 1 };
		auto& enb = test.features.enbSettings;
		enb.Enable = 1;
		enb.EnableProceduralSun = 1;
		enb.SunBillboardTan = .5f;
		enb.ProceduralSunDiskCos = .99f;
		enb.ProceduralSunHaloCos = .9f;
		enb.ProceduralSunEdgeSoftness = .1f;
		enb.ProceduralSunDiskRadiance = 1;
		enb.ProceduralSunRadianceLimit = 1;
		constexpr Pixel sprite{ .5f, .25f, .125f, 1 };
		test.Texture(0, sprite);
		test.draw.ExtraShaderDescriptor = forward::kIsSun;
		test.Expect("Preset sky disabled", sprite);
		test.host.PresetSky = 1;
		test.draw.ExtraShaderDescriptor = forward::kIsSun | forward::kIsSunGlare;
		test.Expect("Glare has no procedural disc", sprite);
		test.draw.ExtraShaderDescriptor = forward::kIsSun;
		// Hestroffer profile at unit mu, divided by its per-channel disc mean.
		constexpr Pixel centre{ 1.1961985f, 1.2497657f, 1.3164824f, 1 };
		test.Expect("Sun disc centre", centre);
		test.input.position = { 1, 0, 0 };
		test.Expect("Outside disc", {});
		test.input.position = { .32707033f, 0, .945f };
		enb.ProceduralSunHaloIntensity = 1;
		enb.ProceduralSunHaloFalloff = 2;
		test.Expect("Angular halo midpoint", { 1, 1, 1, .25f });
		enb.ProceduralSunHaloIntensity = 0;
		test.input.position = { 0, 0, 1 };
		test.Texture(0, { 1, 1, 1, 0 });
		test.Expect("Transparent sun centre", {});
		test.Texture(0, sprite);
		test.Texture(render::kCanonicalDepthSlot.first, { .25f });
		test.Expect("Reflection ignores scene depth", centre);
		test.draw.ExtraShaderDescriptor |= forward::kInWorld;
		test.Expect("World sun behind geometry", { centre[0], centre[1], centre[2], 0 });
		test.Texture(render::kCanonicalDepthSlot.first, {});
		test.Expect("Missing world depth", centre);
		test.Texture(render::kCanonicalDepthSlot.first, { 1 });
		test.Expect("Sky depth", centre);
		test.Bind({ "TEX", "HDR_OUTPUT" }, true);
		test.frame.HDRData = { 1, 200, 1000, 0 };
		test.Texture(0, { 1, 1, 1, 1 });
		test.Expect("Procedural sun avoids a second HDR gain", centre);
		test.draw.ExtraShaderDescriptor = forward::kIsSun | forward::kIsSunGlare | forward::kInWorld;
		test.Expect("Glare retains HDR gain", { 5, 5, 5, 1 });
		test.draw.ExtraShaderDescriptor = forward::kIsSun | forward::kInWorld;
		enb.EnableProceduralSun = 0;
		test.Expect("Texture sun retains HDR gain", { 5, 5, 5, 1 });
		test.frame.HDRData = {};
	}

	void CheckStars(WorldFixture& test)
	{
		test.Bind({ "TEX" }, true);
		test.input = {};
		test.host.PresetSky = 1;
		auto& enb = test.features.enbSettings;
		enb.MoonCurve = 2;
		constexpr Pixel sprite{ .5f, .25f, .125f, 1 };
		test.Texture(0, sprite);
		test.draw.ExtraShaderDescriptor = 0;
		test.Expect("Unflagged sprite", sprite);
		test.draw.ExtraShaderDescriptor = forward::kIsMoon;
		test.Expect("Moon curve once", { .25f, .0625f, .015625f, 1 });
		test.input.u = .999f;
		test.Expect("Moon texture border", {});
		test.input.u = .5f;
		test.draw.ExtraShaderDescriptor = 0;
		test.Bind({ "HORIZFADE" }, true);
		test.Texture(0, { .5f, .25f, .125f, .5f });
		test.input.color = { .5f, 1, 1, .8f };
		test.input.fade = .75f;
		enb.StarsCurve = .5f;
		enb.StarsIntensity = 2;
		test.host.PresetSky = 0;
		test.Expect("Stock star fade", { .375f, .375f, .1875f, .3f });
		test.host.PresetSky = 1;
		// Halfway from colour to its fourth power before vertex tint and stock gain.
		constexpr Pixel stars{ .421875f, .380859375f, .187866211f, .3f };
		test.Expect("Stellar curve and intensity", stars);
		enb.EnableAnimatedStars = 1;
		enb.StarsAnimationDensity = enb.StarsAnimationIntensity = 4;
		enb.StarsAnimationTime = 1;
		test.Expect("Uniform star alpha has no twinkle", stars);
		enb.EnableCloudsScattering = 1;
		test.Expect("Zenith extinction", stars);
		test.input.position = { 1, 0, 0 };
		test.Expect("Horizon extinction", { stars[0], stars[1] * .206331f, stars[2] * .00188992f, stars[3] * .00132229f });
	}

	void CheckDome(WorldFixture& test)
	{
		test.Bind({ "DITHER" }, true);
		test.input = {};
		test.Texture(2, { .25f });  // Zero net dither.
		auto& enb = test.features.enbSettings;
		enb = {};
		enb.Enable = enb.UseProceduralGradientWeights = 1;
		enb.ProceduralGradientWeightCurve = 2;
		test.host.PresetSky = 0;
		test.Expect("Stock sky colour", test.input.color);
		test.host.PresetSky = 1;
		test.Expect("Dome zenith", { 0, 0, 1, 1 });
		test.input.position = { .8660254f, 0, .5f };
		test.Expect("Dome half height", { .25f, 0, .75f, 1 });
		test.input.position = { 1, 0, 0 };
		test.Expect("Dome horizon", { 1, 0, 0, 1 });
		test.input.position = { 0, 0, 1 };
		enb.EnableCloudsScattering = 1;
		enb.SkyScatteringSunDirection[2] = 1;
		enb.SkyScatteringIntensity = enb.SkyScatteringAmount = 1;
		enb.SkyScatteringColor[0] = .2f;
		enb.SkyScatteringColor[1] = .4f;
		enb.SkyScatteringColor[2] = .6f;
		test.Expect("Sky scattering", { .2f, .4f, .6f, 1 });
		enb.EnableCloudsScattering = 0;
		enb.FixBlackCrush = 1;
		test.Texture(2, { .5f });
		test.Expect("Bright dome multiplicative dither", { 0, 0, 1.01953125f, 1 });
		enb.UseProceduralGradientWeights = 0;
		test.input.color = {};
		test.Expect("Black dome additive dither", { .001953125f, .001953125f, .001953125f, 1 });
	}

	void CheckClouds(WorldFixture& test)
	{
		test.Bind({ "TEX", "CLOUDS" }, true);
		test.input = {};
		test.input.color[3] = .8f;
		test.Texture(0, { .5f, .25f, .125f, .5f });
		auto& enb = test.features.enbSettings;
		enb = {};
		enb.Enable = 1;
		enb.CloudsCurve = 2;
		enb.CloudsIntensity = enb.CloudsVertexAlphaBoost = 1;
		enb.CloudsColorFilter[0] = .5f;
		enb.CloudsColorFilter[1] = 1;
		enb.CloudsColorFilter[2] = 2;
		test.host.PresetCloudOpacity = .5f;
		test.host.PresetSky = 0;
		test.Expect("Stock cloud", { .5f, .25f, .125f, .4f });
		test.host.PresetSky = 1;
		test.Expect("Cloud colour and opacity", { .125f, .0625f, .03125f, .3f });
		test.Bind({ "TEX", "CLOUDS", "TEXFADE" }, true);
		test.technique[0] = .7f;
		test.Expect("Fading cloud", { .125f, .0625f, .03125f, .15f });
		test.Bind({ "TEX", "CLOUDS", "TEXLERP" }, true);
		test.Texture(1, { 0, .25f, .375f, 1 });
		test.technique[0] = .5f;
		test.Expect("Cloud crossfade before curve", { .03125f, .0625f, .125f, .525f });
	}

	void CheckVolumetricFog(WorldFixture& test)
	{
		// 0x00805015 in both stock tables. b1 holds tint and light influence,
		// b2 contains the property colour and alpha threshold at c13/c14.
		test.BindVolume({});
		test.input = {};
		test.host = {};
		test.features = {};
		test.frame = {};
		test.frame.BufferDim = { 1, 1, 1, 1 };
		test.frame.CameraData = { 4096, 1, 4095, 4096 };
		test.frame.SunDirection = { 0, 0, 1, 0 };
		test.frame.DirLightColor = { 1, 2, 3, 0 };
		test.draw.ExtraShaderDescriptor = forward::kInWorld;
		test.material[0] = { 2, 1, .5f, 1 };
		test.material[2] = { 1, 10 };
		test.geometry[13] = { .5f, .5f, .5f, 1 };
		test.geometry[14] = { 0, 1 };
		test.Texture(0, { .5f, .5f, .5f, 1 });
		test.Texture(3, { 1 });
		test.Texture(4, { 1, 1, 1, .8f });
		test.features.linearLightingSettings.directionalLightMult = 1;
		test.features.linearLightingSettings.ambientMult = 1;
		auto& fog = test.features.enbSettings;
		fog.Enable = 1;
		fog.VolumetricFogColorFilter[0] = .5f;
		fog.VolumetricFogColorFilter[1] = 1;
		fog.VolumetricFogColorFilter[2] = 2;
		fog.VolumetricFogIntensity = 4;
		fog.VolumetricFogCurve = 2;
		fog.VolumetricFogOpacity = .5f;
		fog.VolumetricFogEnableShadows = 1;
		fog.VolumetricFogShadowAmount = .75f;
		constexpr Pixel authored{ .5f, .25f, .125f, .8f };
		constexpr Pixel unshadowed{ 1, .5f, .25f, .4f };
		constexpr Pixel halfShadow{ .625f, .3125f, .15625f, .4f };
		test.Expect("Stock volume", authored);
		test.host.PresetMaterials = 1;
		test.Expect("Volume curve before property colour, no shadow source", unshadowed);
		test.geometry[14][0] = .6f;
		test.Expect("Volume opacity before alpha test", { -4, -4, -4, -4 });
		test.geometry[14][0] = 0;
		test.BindVolume({ "ADDBLEND" });
		test.Expect("Additive effect excluded", authored);
		test.BindVolume({ "RGB_FALLOFF", "MULTBLEND" });
		test.Expect("Multiply effect excluded", { .6f, .4f, .3f, .8f });
		test.BindVolume({ "PREMULTIPLY_ALPHA" });
		test.Expect("Volume premultiplication", { .4f, .2f, .1f, .4f });
		test.input.fade = .5f;
		test.BindVolume({ "RGB_FALLOFF" });
		test.Expect("Volume RGB falloff", { .25f, .125f, .0625f, .4f });
		test.BindVolume({ "RGB_FALLOFF", "PREMULTIPLY_ALPHA" });
		test.Expect("Volume falloff and premultiplication", { .1f, .05f, .025f, .4f });
		test.input.fade = 1;
		test.BindVolume({ "TERRAIN_SHADOWS" });
		auto& field = test.features.terraOccSettings;
		field.Offset[0] = field.Offset[1] = .5f;
		field.ZRange[1] = 6144;
		test.Texture(render::kTerrainShadowsHeightSlot.first, { 1, 1 });
		test.Expect("Inactive terrain", unshadowed);
		field.EnableTerrainShadow = 1;
		test.Expect("Volume fully shadowed", { .25f, .125f, .0625f, .4f });
		fog.VolumetricFogEnableShadows = 0;
		test.Expect("Volume shadows disabled", unshadowed);
		fog.VolumetricFogEnableShadows = 1;
		test.frame.InInterior = 1;
		test.Expect("Interior volume", unshadowed);
		test.frame.InInterior = 0;
		test.draw.ExtraShaderDescriptor = 0;
		test.Expect("Non-world volume", unshadowed);
		test.draw.ExtraShaderDescriptor = forward::kInWorld;
		// 6144 * .25 - 256 = 1280, halfway through the ray centred at 1024 + 256.
		test.Texture(render::kTerrainShadowsHeightSlot.first, { .25f, .25f });
		test.Expect("Four of eight terrain samples", halfShadow);
		test.BindVolume({ "CLOUD_SHADOWS" });
		test.Texture(render::kCloudShadowsSlot.first, { 1 }, true);
		test.features.cloudShadowsSettings.Opacity = .5f;
		test.Expect("Cloud shadow without terrain", halfShadow);

		// A constant SH ambient of 0.5 survives the shadow. Only direct light varies.
		constexpr float ambient = .5f / .28209479f;
		test.frame.AmbientSHR.x = test.frame.AmbientSHG.x = test.frame.AmbientSHB.x = ambient;
		fog.VolumetricFogEnableLighting = 1;
		test.Expect("Cloud shadow on scene light", { .25f, .1875f, .125f, .4f });
		test.BindVolume({ "TERRAIN_SHADOWS", "CLOUD_SHADOWS", "VOLUMETRIC_SHADOWS" });
		test.Expect("Cloud and terrain multiply", { .1875f, .125f, .078125f, .4f });
		test.Texture(render::kTerrainShadowsHeightSlot.first, { 1, 1 });
		test.Expect("Shadow leaves ambient", { .125f, .0625f, .03125f, .4f });
		fog.VolumetricFogEnableShadows = 0;
		test.Expect("Scene light replaces property colour", { .375f, .3125f, .21875f, .4f });
		test.host.PresetMaterials = 0;
		test.frame.AmbientSHR = test.frame.AmbientSHG = test.frame.AmbientSHB = {};
		test.Expect("Stock falloff shadow restored", { 0, 0, 0, .8f });
	}
}

void CheckBorders(const std::filesystem::path& root);
void CheckRays(const std::filesystem::path& root);

int TestWorldShaders(const std::filesystem::path& root)
try {
	WorldFixture test(root);
	CheckLighting(test);
	CheckFog(test);
	CheckVignette(test);
	CheckSun(test);
	CheckStars(test);
	CheckDome(test);
	CheckClouds(test);
	CheckVolumetricFog(test);
	CheckBorders(root);
	CheckRays(root);
	std::printf("World shader WARP checks passed (%d samples)\n", test.samples);
	return 0;
} catch (const std::exception& e) {
	std::fprintf(stderr, "%s\n", e.what());
	return 1;
}
