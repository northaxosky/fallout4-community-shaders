#include "../features/ScreenSpaceGI/src/ScreenSpaceGIConstants.h"
#include "Render/ForwardDraw.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderPass.h"

#include <DirectXPackedVector.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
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

		void EffectCamera()
		{
			render::FrameDataCB camera{};
			DirectX::XMStoreFloat4x4(&camera.CameraViewInverse, DirectX::XMMatrixIdentity());
			DirectX::XMStoreFloat4x4(&camera.CameraProjInverse, DirectX::XMMatrixScaling(1, 1, 1024));
			camera.CameraPosAdjust.z = 256;
			camera.DynamicResolutionParams1 = camera.DynamicResolutionParams2 = { 1, 1, 1, 1 };
			Constants(render::kFrameDataSlot, camera);
		}

		void BindVolume(std::initializer_list<const char*> flags)
		{
			EffectCamera();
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
			const auto path = volume ? shaderRoot / "Effect.hlsl" : sky ? shaderRoot / "Sky.hlsl" :
			                                                              fixture;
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

		void CheckAlbedo();
		void CheckCinematic();
		void CheckContactShadow();
		void CheckGIPrepare();
		void CheckGIResolve(int mip, const char* mode);
		void CheckGIFilter();
		void CheckGIPyramid(int quarters, const char* mode);
		void CheckGIHistory();
		void CheckGIBounds();
		void CheckGIHorizon();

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

	void WorldFixture::CheckAlbedo()
	{
		using cs::shader_test::Surface;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		passes.Triangle(shaderRoot);
		constexpr Pixel base{ .5f, .25f, .75f, 1 };
		constexpr Pixel second{ .25f, .75f, .5f, 1 };
		const D3D11_SUBRESOURCE_DATA first{ base.data(), sizeof(Pixel) }, next{ second.data(), sizeof(Pixel) };
		Surface albedo(device.Get(), 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &first);
		Surface layer(device.Get(), 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &next);
		Surface result(device.Get(), 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
		std::array<Pixel, 32> params{};
		params[0][2] = .375f;
		passes.Constants(12, std::array<Pixel, 64>{});
		passes.Constants(render::kFO4SharedDataSlot, render::FO4SharedDataCB{});
		ComPtr<ID3D11SamplerState> point;
		context->PSGetSamplers(0, 1, &point);
		context->PSSetSamplers(5, 1, point.GetAddressOf());
		ID3D11ShaderResourceView* empty = nullptr;
		context->PSSetShaderResources(4, 1, &empty);
		context->PSSetShaderResources(5, 1, layer.srv.GetAddressOf());
		context->PSSetSamplers(9, 1, point.GetAddressOf());
		context->PSSetShaderResources(9, 1, layer.srv.GetAddressOf());
		const auto fixture = std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "PresetAlbedo.hlsl";
		bool matches = true;
		for (const auto* mode : { "mesh", "GRASS", "LANDSCAPE", "SKIN_TINT", "HAIR", "FACE", "MENU_SCREEN", "unowned",
				 "skinVertex", "skinBlend", "eyeBlend", "eyeGradient", "cutGradient" }) {
			const std::string_view kind(mode);
			cs::shader_test::Defines defines{ { "AE", "1" } };
			if (kind != "unowned")
				defines.emplace_back("EFFECTS11_WET", "1");
			const bool skin = kind == "skinVertex" || kind == "skinBlend";
			const bool cut = kind == "cutGradient";
			const bool eye = kind == "eyeBlend" || kind == "eyeGradient" || cut;
			if (eye) {
				defines.emplace_back("EYE", "1");
				defines.emplace_back("DISMEMBERMENT", "1");
				defines.emplace_back("BLEND", "1");
				if (cut)
					defines.emplace_back("CUT_SURFACE", "1");
			} else if (skin) {
				defines.emplace_back("SKIN_TINT", "1");
			} else if (kind != "mesh" && kind != "unowned") {
				defines.emplace_back(mode, "1");
			}
			if (kind == "HAIR" || kind == "eyeGradient" || cut)
				defines.emplace_back("GRADIENT_REMAP", "1");
			params[2] = { eye ? 1.f : 0.f, 0, 0, kind == "skinBlend" ? .5f : 0.f };
			passes.Constants(2, params);
			const bool tinted = kind != "HAIR" && kind != "SKIN_TINT";
			if (tinted)
				defines.emplace_back("VC", "1");
			const auto shader = passes.Pixel(shaderRoot, fixture, "main", defines);
			for (const float power : { 0.f, 1.f, 2.f, 1.3f }) {
				render::SharedFeatureDataCB data{};
				data.enbSettings.Enable = power != 0;
				data.enbSettings.ColorPow = power == 0 ? 2.f : power;
				passes.Constants(render::kFeatureDataSlot, data);
				passes.Draw(shader.Get(), result, albedo.srv.Get(), layer.srv.Get());
				const auto actual = result.Read<Pixel>(context.Get()).front();
				constexpr Pixel vertex{ .5f, .25f, 1, 1 };
				Pixel expected{};
				for (UINT c = 0; c < 3; ++c) {
					const float value = kind == "LANDSCAPE" ? .5f * (base[c] + second[c]) : (kind == "HAIR" || cut) ? second[c] :
					                                                                                                  base[c];
					const float exponent = power == 0 || kind == "unowned" || kind == "MENU_SCREEN" ? 1 : power;
					float color = std::pow(value, exponent) * (tinted && !cut ? vertex[c] : 1);
					// FO4 soft light at black squares its input. Blend at half strength.
					if (kind == "skinBlend")
						color = .5f * (color + color * color);
					expected[c] = color;
				}
				expected[3] = kind == "HAIR" ? base[1] : eye ? 1.f :
				                                               params[0][2];
				for (UINT c = 0; c < 4; ++c) {
					if (!std::isfinite(actual[c]) || std::abs(actual[c] - expected[c]) > .0002f) {
						std::printf("%s ColorPow %.2f, channel %u: expected %.6f, got %.6f\n", mode, power, c, expected[c], actual[c]);
						matches = false;
						break;
					}
				}
				++samples;
			}
		}
		context->PSSetShaderResources(5, 1, &empty);
		context->PSSetShaderResources(9, 1, &empty);
		if (!matches)
			throw std::runtime_error("Deferred albedo, vertex colour or material alpha mismatch");
	}

	// Run the cinematic replacement, including the visor branch which is absent
	// from the stock identity corpus. Use the opposite scene slot for OG.
	void WorldFixture::CheckCinematic()
	{
		using cs::shader_test::Surface;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		passes.Triangle(shaderRoot);
		constexpr UINT w = 256, h = 192;
		std::vector<Pixel> pixels(w * h);
		for (UINT i = 0; i < w * h; ++i)
			pixels[i] = { (i % 8) / 8.0f, ((i / w) % 8) / 8.0f, 0.5f, 1.0f };
		const D3D11_SUBRESOURCE_DATA data{ pixels.data(), w * sizeof(Pixel) };
		Surface image(device.Get(), w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &data);
		Surface result(device.Get(), w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
		constexpr Pixel original{ 0.2f, 0.3f, 0.4f, 1.0f };
		const D3D11_SUBRESOURCE_DATA texel{ original.data(), sizeof(Pixel) };
		Surface scene(device.Get(), 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &texel);
		std::array<Pixel, 6> params{};
		params[1] = { 1, 1, 1, 0.02f };
		params[2] = params[4] = { 1, 1, 1, 1 };
		params[5] = { 0.2f, 0.4f, 0.6f, 0.25f };
		passes.Constants(2, params);
		Texture(2, { .5f, 0, 0, 0 });
		D3D11_SAMPLER_DESC desc{};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		ComPtr<ID3D11SamplerState> sampler;
		Check(device->CreateSamplerState(&desc, &sampler));
		for (UINT slot = 0; slot < 4; ++slot)
			context->PSSetSamplers(slot, 1, sampler.GetAddressOf());

		for (const auto* runtime : { "OG", "NG", "AE" }) {
			const bool og = std::string_view(runtime) == "OG";
			const auto normal = passes.Pixel(shaderRoot, "FO4/Effects11/Tonemap.ps.hlsl", "main", { { runtime, "1" } });
			const auto fade = passes.Pixel(shaderRoot, "FO4/Effects11/Tonemap.ps.hlsl", "main", { { runtime, "1" }, { "FADE", "1" } });
			const auto run = [&](float visor, bool mask, bool fading, bool hdr, bool menu, bool preset = true) {
				render::SharedDataCB shared{};
				shared.Timer = 1.25f;
				shared.HDRData = { hdr ? 1.f : 0.f, 200.f, 1000.f, menu ? 1.f : 0.f };
				passes.Constants(render::kSharedDataSlot, shared);
				render::FO4SharedDataCB settings{};
				settings.PresetVisor = visor;
				passes.Constants(render::kFO4SharedDataSlot, settings);
				Texture(3, { 0, 0, 0, mask ? 4.f / 255 : 0.f });
				auto* output = preset ? image.srv.Get() : nullptr;
				context->PSSetShaderResources(render::kEffectOutputSlot.first, 1, &output);
				passes.Draw(fading ? fade.Get() : normal.Get(), result, og ? nullptr : scene.srv.Get(), og ? scene.srv.Get() : nullptr);
				auto values = result.Read<Pixel>(context.Get());
				for (UINT i = 0; i < w * h; ++i) {
					for (UINT channel = 0; channel < 3; ++channel) {
						float expected = std::pow(pixels[i][channel], 2.2f);
						if (hdr && !menu)
							expected += 4 * std::pow(expected, 2.75f);
						if (fading)
							expected = std::lerp(expected, params[5][channel], params[5][3]);
						const float actual = values[i][channel];
						if (!std::isfinite(actual) || (mask && actual != original[channel]) ||
							(preset && !mask && visor == 0 && std::abs(actual - expected) > .0002f))
							throw std::runtime_error(std::string(runtime) + " cinematic conversion, mask or fade");
					}
				}
				++samples;
				return values;
			};
			const auto clean = run(0, false, false, false, false);
			const auto wet = run(1, false, false, false, false);
			run(1, true, true, true, false);
			run(0, false, true, false, false);
			run(0, false, false, true, false);
			const auto restored = run(0, false, false, true, true);
			const auto fallback = run(0, false, false, false, false, false);
			if (clean == wet || clean != restored || clean == fallback || fallback != run(1, false, false, false, false, false))
				throw std::runtime_error(std::string(runtime) + " visor isolation or missing effect fallback");
		}
	}

	void WorldFixture::CheckContactShadow()
	{
		using cs::shader_test::Surface;
		using Pair = std::array<float, 2>;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		const auto shader = passes.Pixel(shaderRoot, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "ContactShadow.hlsl", "main",
			{ { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" } });
		passes.Triangle(shaderRoot);
		// The centre is lit with one third transmission. Neighbours carry the opposite signal.
		std::array<std::array<std::uint8_t, 2>, 81> masks{};
		masks.fill({ 0, 255 });
		masks[40] = { 255, 85 };
		const D3D11_SUBRESOURCE_DATA initial{ masks.data(), 9 * 2 };
		Surface mask(device.Get(), 9, 9, DXGI_FORMAT_R8G8_UNORM, 0, &initial);
		Surface result(device.Get(), 1, 1, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_RENDER_TARGET);
		context->PSSetShaderResources(render::kScreenSpaceShadowsMaskSlot.first, 1, mask.srv.GetAddressOf());
		const auto run = [&](float centre, float tap, UINT bits, float angle, float visibility, float transmission) {
			std::array<Pair, 81> depths{};
			depths.fill({ tap, angle });
			depths[40][0] = centre;
			const D3D11_SUBRESOURCE_DATA z{ depths.data(), UINT(9 * sizeof(Pair)) };
			Surface depth(device.Get(), 9, 9, DXGI_FORMAT_R32G32_FLOAT, 0, &z);
			render::FO4SharedDataCB shared{};
			shared.EnabledScreenSpaceShadows = bits;
			passes.Constants(render::kFO4SharedDataSlot, shared);
			passes.Draw(shader.Get(), result, depth.srv.Get());
			const auto pixel = result.Read<Pair>(context.Get()).front();
			std::printf("Contact depth %.6f/%.6f, flags %u, angle %.3f, received %.6f/%.6f\n", centre, tap, bits, angle, pixel[0], pixel[1]);
			if (!(std::abs(pixel[0] - visibility) < .0001f && std::abs(pixel[1] - transmission) < .0001f))
				throw std::runtime_error("Unexpected contact shadow visibility or transmission");
			++samples;
		};
		run(.009f, .009f, 7, 1, .25f, 5.f / 6);
		run(.99f, .99f, 3, 1, .25f, 5.f / 6);
		run(.009f, .009f, 0, 1, 1, 1);
		run(.009f, .009f, 3, 1, 1, 1);
		run(.009f, .009f, 7, 0, 1, 1);
		run(.009f, .009f, 7, -.125f, .625f, 11.f / 12);
		run(.9f, .99f, 3, 1, 1, 1.f / 3);
		run(.009f, .0099f, 7, 1, 1, 1.f / 3);
		run(.0099f, .0101f, 7, 1, 1, 1.f / 3);
		run(.0101f, .0099f, 7, 1, 1, 1.f / 3);
		run(.01f, .010001f, 7, 1, 1, 1.f / 3);
		run(.99f, .99f, 1, 1, 1, 1.f / 3);
		run(.009f, .0090078125f, 7, 1, .4f, 11.f / 15);
		// Equal projection depths on different cameras must never be merged.
		run(.009f, .91f / 1.01f, 7, 1, 1, 1.f / 3);
		run(.91f / 1.01f, .009f, 7, 1, 1, 1.f / 3);
		ID3D11ShaderResourceView* empty{};
		context->PSSetShaderResources(render::kScreenSpaceShadowsMaskSlot.first, 1, &empty);
	}

	// A tangent-space bump can cross the view horizon on a front-facing primitive.
	// Test the shipped sphere decode and octahedral output, including hair's distinct path.
	void WorldFixture::CheckGIPrepare()
	{
		using cs::shader_test::Surface;
		using DirectX::PackedVector::XMConvertHalfToFloat;
		using Pair = std::array<float, 2>;
		using Packed = std::array<std::uint16_t, 2>;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		const auto shader = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Prepare.cs.hlsl", "main", { { "FO4CS_SUBSTRATE", "1" }, { "SSGI", "1" } });
		constexpr std::array slopes{ .49f, .51f, .3f, .4f, .6f, .7f, .8f, .9f, -.75f, 1.f };
		constexpr UINT count = UINT(slopes.size());
		std::array<Pair, count> normals{};
		std::array<Pixel, count> materials{};
		for (UINT i = 0; i < count; ++i) {
			const float x = 1.f / std::sqrt(1.f + slopes[i] * slopes[i]);
			normals[i] = { .5f + x / std::sqrt(8.f * (1.f + slopes[i] * x)), .5f };
		}
		materials.back() = { 0, 1, 0, 1.f / 255 };
		const D3D11_SUBRESOURCE_DATA n{ normals.data(), sizeof(normals) };
		const D3D11_SUBRESOURCE_DATA m{ materials.data(), sizeof(materials) };
		Surface normal(device.Get(), count, 1, DXGI_FORMAT_R32G32_FLOAT, 0, &n);
		Surface surface(device.Get(), count, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &m);
		Surface result(device.Get(), count, 1, DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
		cs::features::ssgi::Constants data{};
		data.NDCToViewAdd = { .5f, 0, 0, 0 };
		data.TexDim = data.FrameDim = { float(count), 1.f };
		data.RcpTexDim = data.RcpFrameDim = { 1.f / count, 1.f };
		passes.Constants(1, data);
		passes.Constants(render::kFO4SharedDataSlot, render::FO4SharedDataCB{});
		render::SharedFeatureDataCB settings{};
		settings.hairSpecularSettings.Enabled = 1;
		passes.Constants(render::kFeatureDataSlot, settings);
		for (UINT preset : { 0u, 1u }) {
			cs::features::ssgi::ConsumerCB consumer{};
			consumer.Enabled = 1;
			consumer.Preset = preset;
			passes.Constants(render::kSsgiConsumerSlot.first, consumer);
			context->ClearUnorderedAccessViewFloat(result.uav.Get(), Pixel{ -1, -1 }.data());
			passes.Dispatch(shader.Get(), result, 8, normal.srv.Get(), surface.srv.Get());
			const auto values = result.Read<Packed>(context.Get());
			std::printf("AO preset %u, grazing pair U %.6f/%.6f, hair U %.6f\n", preset, XMConvertHalfToFloat(values[0][0]),
				XMConvertHalfToFloat(values[1][0]), XMConvertHalfToFloat(values.back()[0]));
			for (UINT i = 0; i < count; ++i) {
				// Octahedral packing negates the normal. A vertical strand faces the eye.
				// The penultimate normal exercises the octahedral fold outside the prepass range.
				const float expected = i + 1 == count ? 2.f / 3 : slopes[i] < 0 ? 0.f :
				                                                                  .5f - .5f / (1.f + slopes[i]);
				const float v = slopes[i] < 0 ? 5.f / 7 : .5f;
				if (!(std::abs(XMConvertHalfToFloat(values[i][0]) - expected) < .001f && std::abs(XMConvertHalfToFloat(values[i][1]) - v) < .001f))
					throw std::runtime_error("Unexpected prepared AO normal at sample " + std::to_string(i));
				++samples;
			}
		}
	}

	// Compare the preset resolves with a double precision four-tap
	// reconstruction. Only the top-left rectangle of each allocation is live.
	void WorldFixture::CheckGIResolve(int mip, const char* mode)
	{
		using cs::shader_test::Surface;
		using DirectX::PackedVector::XMConvertFloatToHalf;
		using DirectX::PackedVector::XMConvertHalfToFloat;
		using Luma = std::array<std::uint16_t, 4>;
		using Chroma = std::array<std::uint16_t, 2>;
		using Channels = std::array<double, 7>;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		const auto shader = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Resolve.cs.hlsl", "main", { { mode, "" } });
		constexpr int pitch = 24, rows = 16;
		const auto unpack = [](std::uint16_t ao, Luma y, Chroma c) -> Channels {
			return { ao / 65535.0, XMConvertHalfToFloat(y[0]), XMConvertHalfToFloat(y[1]), XMConvertHalfToFloat(y[2]),
				XMConvertHalfToFloat(y[3]), XMConvertHalfToFloat(c[0]), XMConvertHalfToFloat(c[1]) };
		};
		const auto run = [&](const char* label, int width, int height, int step, bool constant = false) {
			const int w = mip ? width >> mip : std::max(1, width * 3 / 4);
			const int h = mip ? height >> mip : std::max(1, height * 3 / 4);
			cs::features::ssgi::Constants data{};
			data.TexDim = { float(pitch), float(rows) };
			data.RcpTexDim = { 1.f / pitch, 1.f / rows };
			data.FrameDim = { float(width), float(height) };
			data.RcpFrameDim = { 1.f / width, 1.f / height };
			data.AOPower = 2.25f;
			passes.Constants(1, data);

			std::array<std::array<std::uint16_t, pitch * rows>, 3> pyramid{};
			auto& depth = pyramid[0];
			std::array<std::uint16_t, pitch * rows> ao{};
			std::array<Luma, pitch * rows> luma{};
			std::array<Chroma, pitch * rows> chroma{};
			depth.fill(XMConvertFloatToHalf(4096.f));
			ao.fill(65535);
			for (int y = 0; y < height; ++y) {
				for (int x = 0; x < width; ++x) {
					const int slope = step > 2 ? (x + 3 * y) % 5 : 0;
					depth[y * pitch + x] = XMConvertFloatToHalf(float(19 + (x < width / 2 ? 0 : step) + slope));
					if (x >= w || y >= h)
						continue;
					const int i = y * pitch + x;
					const float u = constant ? .375f : (x + 1) / 16.f;
					const float v = constant ? .25f : (y + 1) / 16.f;
					ao[i] = static_cast<std::uint16_t>(4096 + 32768 * u + 24576 * v);
					luma[i] = { XMConvertFloatToHalf(u), XMConvertFloatToHalf(v), XMConvertFloatToHalf(u * v), XMConvertFloatToHalf(.5f - u) };
					chroma[i] = { XMConvertFloatToHalf(v - u), XMConvertFloatToHalf(.5f * v - .375f) };
				}
			}

			const auto source = [&](DXGI_FORMAT format, const auto& pixels) {
				const D3D11_SUBRESOURCE_DATA initial{ pixels.data(), UINT(pitch * sizeof(pixels[0])) };
				return Surface(device.Get(), pitch, rows, format, 0, &initial);
			};
			// The depth SRV has real mips. Poison the unused rows and columns at
			// each level so a wrong mip or unclamped tap changes the reconstruction.
			D3D11_SUBRESOURCE_DATA levels[3]{};
			for (int level = 0; level <= mip; ++level) {
				auto& pixels = pyramid[level];
				levels[level] = { pixels.data(), UINT(pitch * sizeof(pixels[0])) };
				if (!level)
					continue;
				pixels.fill(XMConvertFloatToHalf(4096.f));
				const auto& prev = pyramid[level - 1];
				for (int y = 0; y < (height >> level); ++y) {
					for (int x = 0; x < (width >> level); ++x) {
						const int i = 2 * (y * pitch + x);
						const float sum = XMConvertHalfToFloat(prev[i]) + XMConvertHalfToFloat(prev[i + 1]) +
						                  XMConvertHalfToFloat(prev[i + pitch]) + XMConvertHalfToFloat(prev[i + pitch + 1]);
						pixels[y * pitch + x] = XMConvertFloatToHalf(.25f * sum);
					}
				}
			}
			const D3D11_TEXTURE2D_DESC desc{ pitch, rows, UINT(mip + 1), 1, DXGI_FORMAT_R16_FLOAT, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
			ComPtr<ID3D11Texture2D> z;
			ComPtr<ID3D11ShaderResourceView> depthView;
			Check(device->CreateTexture2D(&desc, levels, &z));
			Check(device->CreateShaderResourceView(z.Get(), nullptr, &depthView));
			const auto a = source(DXGI_FORMAT_R16_UNORM, ao);
			const auto yIn = source(DXGI_FORMAT_R16G16B16A16_FLOAT, luma);
			const auto cIn = source(DXGI_FORMAT_R16G16_FLOAT, chroma);
			Surface aOut(device.Get(), pitch, rows, DXGI_FORMAT_R16_UNORM, D3D11_BIND_UNORDERED_ACCESS);
			Surface yOut(device.Get(), pitch, rows, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			Surface cOut(device.Get(), pitch, rows, DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			ID3D11ShaderResourceView* inputs[]{ depthView.Get(), a.srv.Get(), yIn.srv.Get(), cIn.srv.Get() };
			ID3D11UnorderedAccessView* outputs[]{ aOut.uav.Get(), yOut.uav.Get(), cOut.uav.Get() };
			constexpr Pixel guard{ 1, -2, 3, -4 };
			for (auto* view : outputs)
				context->ClearUnorderedAccessViewFloat(view, guard.data());
			context->CSSetShaderResources(0, 4, inputs);
			context->CSSetUnorderedAccessViews(0, 3, outputs, nullptr);
			context->CSSetShader(shader.Get(), nullptr, 0);
			context->Dispatch(pitch / 8, rows / 8, 1);
			ID3D11ShaderResourceView* emptyInputs[4]{};
			ID3D11UnorderedAccessView* emptyOutputs[3]{};
			context->CSSetShaderResources(0, 4, emptyInputs);
			context->CSSetUnorderedAccessViews(0, 3, emptyOutputs, nullptr);
			context->CSSetShader(nullptr, nullptr, 0);
			const auto raw = aOut.Read<std::uint16_t>(context.Get());
			const auto colors = yOut.Read<Luma>(context.Get());
			const auto hues = cOut.Read<Chroma>(context.Get());

			const auto reference = [&](int x, int y) {
				const double px = (mip ? (x + .5) / (1 << mip) : (x + .5) * w / width) - .5;
				const double py = (mip ? (y + .5) / (1 << mip) : (y + .5) * h / height) - .5;
				const int left = int(std::floor(px)), top = int(std::floor(py));
				std::array<int, 4> taps{};
				std::array<double, 4> depths{}, weights{};
				double average = 0;
				for (int tap = 0; tap < 4; ++tap) {
					const int tx = left + tap % 2, ty = top + tap / 2;
					const int u = std::clamp(tx, 0, w - 1), v = std::clamp(ty, 0, h - 1);
					taps[tap] = v * pitch + u;
					weights[tap] = (1 - std::abs(px - tx)) * (1 - std::abs(py - ty));
					// At an exact boundary, the centre belongs to the higher full-res texel.
					const int sx = mip ? u : (2 * u + 1) * width / (2 * w);
					const int sy = mip ? v : (2 * v + 1) * height / (2 * h);
					depths[tap] = XMConvertHalfToFloat(pyramid[mip][sy * pitch + sx]);
					average += .25 * depths[tap];
				}
				const auto [nearZ, farZ] = std::minmax_element(depths.begin(), depths.end());
				const bool edge = *farZ - *nearZ >= .1 * average;
				const double center = XMConvertHalfToFloat(depth[y * pitch + x]);
				Channels result{};
				double total = 0;
				for (int tap = 0; tap < 4; ++tap) {
					const double spatial = edge && mip ? 1.0 : weights[tap];
					const double weight = edge ? spatial / (std::abs(depths[tap] - center) + .00001) : spatial;
					const int i = taps[tap];
					const auto sample = unpack(ao[i], luma[i], chroma[i]);
					for (std::size_t channel = 0; channel < result.size(); ++channel)
						result[channel] += weight * sample[channel];
					total += weight;
				}
				for (auto& channel : result)
					channel /= total;
				result[0] = 1 - std::pow(std::max(1 - result[0], 1e-6), data.AOPower);
				return result;
			};

			for (int y = 0; y < rows; ++y) {
				for (int x = 0; x < pitch; ++x) {
					const int i = y * pitch + x;
					const bool inside = x < width && y < height;
					const auto expected = inside ? reference(x, y) : Channels{ 1, 1, -2, 3, -4, 1, -2 };
					const auto actual = unpack(raw[i], colors[i], hues[i]);
					for (std::size_t c = 0; c < expected.size(); ++c) {
						const double quantisation = c == 0 ? 2.0 / 65535 : .001;
						const double tolerance = inside ? quantisation : 0;
						if (!std::isfinite(actual[c]) || std::abs(actual[c] - expected[c]) > tolerance)
							throw std::runtime_error(std::string("SSGI resolve ") + mode + " " + label + " (" + std::to_string(x) + "," + std::to_string(y) +
													 ") channel " + std::to_string(c) + " expected " + std::to_string(expected[c]) + " got " + std::to_string(actual[c]));
					}
					++samples;
				}
			}
		};
		run("constant", 16, 8, 0, true);
		run("aligned crop", 16, 8, 0);
		run("odd crop", 13, 11, 0);
		run("odd edge", 13, 11, 50);
		// Keep the depth step on a mip boundary. Depths 19 and 21 span
		// exactly 10% of their mean when two taps fall on each side.
		run("below threshold", mip == 2 ? 16 : 20, 12, 1);
		run("ten percent edge", mip == 2 ? 16 : 20, 12, 2);
		run("layered edge", 20, 12, 50);
		if (!mip)
			run("single pixel", 1, 1, 0);
	}

	void WorldFixture::CheckGIFilter()
	{
		using cs::features::ssgi::ConsumerCB;
		using cs::shader_test::Surface;
		static_assert(offsetof(ConsumerCB, RenderWidth) == 48 && offsetof(ConsumerCB, RenderHeight) == 52);
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		const auto shader = passes.Pixel(shaderRoot, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "ScreenSpaceGI.hlsl", "main",
			{ { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" }, { "SSGI", "1" } });
		passes.Triangle(shaderRoot);

		// One white corner on black. Matching normals let any stale, grey
		// border texels through the normal test if a tap escapes the crop.
		constexpr UINT width = 9, height = 7, pitch = 12, rows = 10;
		std::array<std::uint16_t, pitch * rows> ao{};
		ao.fill(32768);
		for (UINT y = 0; y < height; ++y)
			std::fill_n(ao.begin() + y * pitch, width, std::uint16_t{});
		ao[(height - 1) * pitch + width - 1] = 65535;
		std::array<std::uint16_t, pitch * rows * 2> normals{};
		normals.fill(DirectX::PackedVector::XMConvertFloatToHalf(.5f));
		const D3D11_SUBRESOURCE_DATA a{ ao.data(), UINT(pitch * sizeof(ao[0])) };
		const D3D11_SUBRESOURCE_DATA n{ normals.data(), UINT(pitch * 2 * sizeof(normals[0])) };
		Surface mask(device.Get(), pitch, rows, DXGI_FORMAT_R16_UNORM, 0, &a);
		Surface normal(device.Get(), pitch, rows, DXGI_FORMAT_R16G16_FLOAT, 0, &n);
		Surface output(device.Get(), width, height, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET);
		ID3D11ShaderResourceView* views[]{ mask.srv.Get(), nullptr, nullptr, normal.srv.Get() };
		context->PSSetShaderResources(render::kSsgiCompositionSlot.first, 4, views);
		ConsumerCB data{};
		data.Enabled = data.Preset = 1;
		data.RenderWidth = width;
		data.RenderHeight = height;
		const auto run = [&](UINT taps, UINT radius) {
			data.FilterTaps = taps;
			data.FilterRadius = float(radius);
			passes.Constants(render::kSsgiConsumerSlot.first, data);
			passes.Draw(shader.Get(), output, nullptr);
			const auto pixels = output.Read<float>(context.Get());
			for (UINT y = 0; y < height; ++y) {
				for (UINT x = 0; x < width; ++x) {
					// Only the centre, east, south and south-east taps can see white.
					const bool right = x == width - 1, bottom = y == height - 1;
					const bool east = x + radius >= width - 1, south = y + radius >= height - 1;
					float expected = right && bottom ? 1.f : 0.f;
					if (taps)
						expected += .5f * ((east && bottom) + (right && south));
					if (taps == 8 && east && south)
						expected += .25f;
					expected /= taps == 8 ? 4.f : (taps == 4 ? 3.f : 1.f);
					const float actual = pixels[y * width + x];
					if (!std::isfinite(actual) || std::abs(actual - expected) > .00002f)
						throw std::runtime_error("SSGI filter " + std::to_string(taps) + " taps, radius " + std::to_string(radius) +
												 " (" + std::to_string(x) + "," + std::to_string(y) + ") expected " + std::to_string(expected) + " got " + std::to_string(actual));
					++samples;
				}
			}
		};
		run(0, 1);
		for (UINT taps : { 4u, 8u }) {
			run(taps, 1);
			run(taps, 2);
		}

		// A quarantined producer may leave its previous b10 and textures bound.
		// Either disabled bit must preserve both terms, even at the white corner.
		const auto composite = passes.Pixel(shaderRoot, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "ScreenSpaceGI.hlsl", "Composition",
			{ { "PSHADER", "1" }, { "FO4CS_SUBSTRATE", "1" }, { "SSGI", "1" } });
		Surface result(device.Get(), width, height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
		data.Combined = 1;
		data.FilterTaps = 0;
		for (UINT bits = 0; bits < 4; ++bits) {
			render::FO4SharedDataCB shared{};
			shared.EnabledScreenSpaceGI = bits & 1;
			data.Enabled = bits >> 1;
			passes.Constants(render::kFO4SharedDataSlot, shared);
			passes.Constants(render::kSsgiConsumerSlot.first, data);
			passes.Draw(composite.Get(), result, nullptr);
			const auto pixels = result.Read<Pixel>(context.Get());
			if (bits == 3) {
				if (pixels.back()[0] != 0.f || pixels.front()[0] != 1.f)
					throw std::runtime_error("SSGI composition failed with both switches enabled");
				samples += 2;
				continue;
			}
			for (const auto& pixel : pixels) {
				if (pixel != Pixel{ 1.f, .375f, .75f, .375f })
					throw std::runtime_error("SSGI changed stock lighting with switch mask " + std::to_string(bits));
				++samples;
			}
		}
		ID3D11ShaderResourceView* empty[4]{};
		context->PSSetShaderResources(render::kSsgiCompositionSlot.first, 4, empty);
	}

	void WorldFixture::CheckGIPyramid(int quarters, const char* mode)
	{
		using cs::shader_test::Surface;
		using namespace DirectX::PackedVector;
		using PackedNormal = std::array<std::uint16_t, 2>;
		using Normal = std::array<std::uint8_t, 2>;
		constexpr int pitch = 48, width = 39, height = 35;
		const int w = width * quarters / 4, h = height * quarters / 4;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		cs::features::ssgi::Constants data{};
		data.TexDim = { float(pitch), float(pitch) };
		data.RcpTexDim = { 1.f / pitch, 1.f / pitch };
		data.FrameDim = { float(width), float(height) };
		data.RcpFrameDim = { 1.f / width, 1.f / height };
		passes.Constants(1, data);
		render::SharedDataCB shared{};
		shared.CameraData = { 12, 4, 8, 48 };
		passes.Constants(render::kSharedDataSlot, shared);

		const auto pyramid = [&](cs::shader_test::Defines flags, const auto& pixels, DXGI_FORMAT input, DXGI_FORMAT output, int activeWidth, int activeHeight) {
			if (mode)
				flags.emplace_back(mode, "");
			const auto shader = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Pyramid.cs.hlsl", "main", flags);
			const D3D11_SUBRESOURCE_DATA initial{ pixels.data(), UINT(pitch * sizeof(pixels[0])) };
			Surface source(device.Get(), pitch, pitch, input, 0, &initial);
			std::vector<Surface> levels;
			ID3D11UnorderedAccessView* targets[5]{};
			for (int level = 0; level < 5; ++level) {
				auto& mip = levels.emplace_back(device.Get(), pitch >> level, pitch >> level, output, D3D11_BIND_UNORDERED_ACCESS);
				targets[level] = mip.uav.Get();
			}
			context->CSSetShader(shader.Get(), nullptr, 0);
			context->CSSetShaderResources(0, 1, source.srv.GetAddressOf());
			context->CSSetUnorderedAccessViews(0, 5, targets, nullptr);
			context->Dispatch((activeWidth + 15) / 16, (activeHeight + 15) / 16, 1);
			ID3D11ShaderResourceView* empty{};
			ID3D11UnorderedAccessView* unbound[5]{};
			context->CSSetShaderResources(0, 1, &empty);
			context->CSSetUnorderedAccessViews(0, 5, unbound, nullptr);
			context->CSSetShader(nullptr, nullptr, 0);
			return levels;
		};

		// Only radiance is already on the reduced grid.
		// Poison the remaining texels as if the previous frame filled the allocation.
		const XMFLOAT3PK poison{ 1024, 512, 256 }, uniform{ 1.25f, 2.5f, .375f };
		std::vector<XMFLOAT3PK> flat(pitch * pitch, poison), field(pitch * pitch, poison);
		std::vector<PackedNormal> normals(pitch * pitch, { XMConvertFloatToHalf(.125f), XMConvertFloatToHalf(.875f) });
		std::vector<float> depth(pitch * pitch, 1.f);
		const auto light = [](int x, int y) -> Pixel {
			return { float(1 + (x & 1) + x / 16), float(2 + (y & 1) + y / 16), .25f * (1 + x / 8 + y / 8), 0 };
		};
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				const int i = y * pitch + x;
				normals[i] = { XMConvertFloatToHalf(.75f), XMConvertFloatToHalf(.625f) };
				depth[i] = ((x ^ y) & 1) ? .75f : 0.f;
				if (x < w && y < h) {
					flat[i] = uniform;
					field[i] = XMFLOAT3PK(light(x, y).data());
				}
			}
		}
		constexpr auto rgb = DXGI_FORMAT_R11G11B10_FLOAT;
		const auto constant = pyramid({ { "SSGI_RADIANCE", "" } }, flat, rgb, rgb, w, h);
		const auto varied = pyramid({ { "SSGI_RADIANCE", "" } }, field, rgb, rgb, w, h);
		const auto encoded = pyramid({ { "SSGI_NORMALS", "" } }, normals, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R8G8_UNORM, w, h);
		const auto linear = pyramid({ { "SSGI_DEPTH", "" }, { "LINEAR_FILTER", "" } }, depth, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16_FLOAT, width, height);
		for (int level = 0; level < 5; ++level) {
			const int side = 1 << level;
			const auto a = constant[level].Read<XMFLOAT3PK>(context.Get());
			const auto b = varied[level].Read<XMFLOAT3PK>(context.Get());
			const auto n = encoded[level].Read<Normal>(context.Get());
			const auto z = linear[level].Read<std::uint16_t>(context.Get());
			for (int y = 0; y < height; y += side) {
				for (int x = 0; x < width; x += side) {
					const auto fail = [&](const char* channel) {
						throw std::runtime_error(std::string("SSGI pyramid ") + channel + " mip " + std::to_string(level) +
												 " at (" + std::to_string(x / side) + "," + std::to_string(y / side) + ")");
					};
					// Average the original footprint, including duplicate edge taps. The
					// final mip contains a truncated source rectangle on both axes.
					const int i = (y / side) * (pitch / side) + x / side;
					Pixel expected{};
					float viewDepth = 0;
					for (int dy = 0; dy < side; ++dy) {
						for (int dx = 0; dx < side; ++dx) {
							const auto sample = light(std::min(x + dx, w - 1), std::min(y + dy, h - 1));
							for (int c = 0; c < 3; ++c)
								expected[c] += sample[c] / (side * side);
							const int sx = std::min(x + dx, width - 1), sy = std::min(y + dy, height - 1);
							viewDepth += (((sx ^ sy) & 1) ? 8.f : 4.f) / (side * side);
						}
					}
					if (XMConvertHalfToFloat(z[i]) != viewDepth)
						fail("view depth");
					++samples;
					if (x >= w || y >= h)
						continue;
					if (a[i].v != uniform.v)
						fail("constant radiance");
					if (b[i].v != XMFLOAT3PK(expected.data()).v)
						fail("varying radiance");
					if (n[i] != Normal{ 191, 159 })
						fail("normal");
					samples += 3;
				}
			}
		}
	}

	void WorldFixture::CheckGIHistory()
	{
		using cs::shader_test::Surface;
		using namespace DirectX::PackedVector;
		constexpr int pitch = 16, width = 11, height = 9, w = 8, h = 6;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		cs::features::ssgi::Constants data{};
		data.TexDim = { float(pitch), float(pitch) };
		data.RcpTexDim = { 1.f / pitch, 1.f / pitch };
		data.FrameDim = { float(width), float(height) };
		data.RcpFrameDim = { 1.f / width, 1.f / height };
		data.GIStrength = 2;
		data.MaxAccumFrames = 16;
		passes.Constants(1, data);
		render::SharedDataCB shared{};
		shared.RcpPreExposure = .25f;
		passes.Constants(render::kSharedDataSlot, shared);

		// Bright sky removes the top row, right column and one entire 2x2 footprint.
		// The left stripe and bottom row retain their fractional coverage.
		std::vector<XMFLOAT3PK> diffuse(pitch * pitch, XMFLOAT3PK(128, 128, 128));
		std::vector<float> deviceDepth(pitch * pitch, .5f);
		std::vector<std::uint16_t> viewDepth(pitch * pitch, XMConvertFloatToHalf(96));
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				if (y == 0 || x == width - 1 || ((x == 4 || x == 5) && (y == 3 || y == 4)))
					deviceDepth[y * pitch + x] = 1;
				else
					diffuse[y * pitch + x] = XMFLOAT3PK(x == 0 ? 2.f : 0.f, x == 0 ? 0.f : 2.f, y == height - 1 ? 2.f : 0.f);
			}
		}
		viewDepth[2 * pitch + 2] = XMConvertFloatToHalf(17);
		viewDepth[2 * pitch + 3] = XMConvertFloatToHalf(18);
		const auto source = [&](DXGI_FORMAT format, const auto& pixels) {
			const D3D11_SUBRESOURCE_DATA initial{ pixels.data(), UINT(pitch * sizeof(pixels[0])) };
			return Surface(device.Get(), pitch, pitch, format, 0, &initial);
		};
		constexpr auto rgb = DXGI_FORMAT_R11G11B10_FLOAT;
		const auto scene = source(rgb, diffuse);
		const auto z = source(DXGI_FORMAT_R16_FLOAT, viewDepth);
		const auto ndc = source(DXGI_FORMAT_R32_FLOAT, deviceDepth);
		const auto motion = source(DXGI_FORMAT_R16G16_FLOAT, std::array<std::uint32_t, pitch * pitch>{});
		Surface radiance(device.Get(), pitch, pitch, rgb, D3D11_BIND_UNORDERED_ACCESS);
		Surface frames(device.Get(), pitch, pitch, DXGI_FORMAT_R8_UNORM, D3D11_BIND_UNORDERED_ACCESS);
		ID3D11ShaderResourceView* views[]{ scene.srv.Get(), z.srv.Get(), nullptr, nullptr, motion.srv.Get(), nullptr, nullptr, nullptr, nullptr, nullptr, ndc.srv.Get() };
		ID3D11UnorderedAccessView* outputs[]{ radiance.uav.Get(), frames.uav.Get() };
		D3D11_SAMPLER_DESC desc{ D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP };
		desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		ComPtr<ID3D11SamplerState> point, linear;
		Check(device->CreateSamplerState(&desc, &point));
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		Check(device->CreateSamplerState(&desc, &linear));
		ID3D11SamplerState* samplers[]{ point.Get(), linear.Get() };
		context->CSSetSamplers(0, 2, samplers);
		context->CSSetShaderResources(0, 11, views);
		for (const bool temporal : { false, true }) {
			cs::shader_test::Defines flags{ { "SSGI_HISTORY", "" }, { "GI", "" }, { "THREE_QUARTER_RES", "" } };
			if (temporal)
				flags.emplace_back("TEMPORAL_DENOISER", "");
			const auto shader = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Working.cs.hlsl", "main", flags);
			constexpr Pixel guard{ 16, 32, 64, 1 };
			for (auto* view : outputs)
				context->ClearUnorderedAccessViewFloat(view, guard.data());
			context->CSSetShader(shader.Get(), nullptr, 0);
			context->CSSetUnorderedAccessViews(0, 2, outputs, nullptr);
			context->Dispatch(2, 2, 1);
			ID3D11UnorderedAccessView* unbound[2]{};
			context->CSSetUnorderedAccessViews(0, 2, unbound, nullptr);
			const auto colors = radiance.Read<XMFLOAT3PK>(context.Get());
			const auto counts = frames.Read<std::uint8_t>(context.Get());
			for (int y = 0; y < pitch; ++y) {
				for (int x = 0; x < pitch; ++x) {
					const bool active = x < w && y < h;
					const bool firstPerson = x == 1 && y == 1;
					const bool sky = x == 3 && y == 2;
					const float red = x == 0 ? 13.f / 16 : 0;
					XMFLOAT3PK expected(guard.data());
					if (active)
						expected = firstPerson || sky ? XMFLOAT3PK(0, 0, 0) : XMFLOAT3PK(red, 1 - red, y == h - 1 ? .75f : 0.f);
					// DepthFadeRange is zero, so no previous surface is eligible.
					const int count = (temporal && active) || firstPerson ? 1 : 255;
					const int i = y * pitch + x;
					if (colors[i].v != expected.v || counts[i] != count)
						throw std::runtime_error(std::string(temporal ? "Temporal" : "Spatial") + " SSGI history mismatch at (" + std::to_string(x) + "," + std::to_string(y) + ")");
					++samples;
				}
			}
			if (!temporal)
				continue;

			// At z=96 one working pixel is 24 world units. Give tap (4,3)
			// a distinct history so a stationary lookup cannot pass by accident.
			data.NDCToViewMul = { 2, -2, 0, 0 };
			data.NDCToViewAdd = { -1, 1, 0, 0 };
			data.DepthFadeRange = { 256, 512 };
			data.DepthDisocclusion = .5f;
			DirectX::XMStoreFloat4x4(&data.PrevInvViewMat, DirectX::XMMatrixIdentity());
			passes.Constants(1, data);
			std::vector<XMFLOAT3PK> previous(pitch * pitch, XMFLOAT3PK(96, .5f, .5f));
			std::vector<std::uint8_t> ages(pitch * pitch, 4);
			std::vector<std::uint16_t> occlusion(pitch * pitch, 16384);
			previous[pitch + 6] = XMFLOAT3PK(512, .5f, .5f);
			ages[3 * pitch + 4] = 8;
			occlusion[3 * pitch + 4] = 49152;
			const auto geometryIn = source(rgb, previous);
			const auto ageIn = source(DXGI_FORMAT_R8_UNORM, ages);
			const auto aoIn = source(DXGI_FORMAT_R16_UNORM, occlusion);
			const auto shifted = source(DXGI_FORMAT_R16G16_FLOAT, std::vector<std::array<std::uint16_t, 2>>(pitch * pitch, { XMConvertFloatToHalf(.125f), 0 }));
			Surface aoOut(device.Get(), pitch, pitch, DXGI_FORMAT_R16_UNORM, D3D11_BIND_UNORDERED_ACCESS);
			const auto probe = [&](const char* name, bool moving, float previousOffset, float clipShift, float clipW, int expectedCount) {
				render::FrameDataCB camera{};
				camera.CameraViewInverse = data.PrevInvViewMat;
				camera.CameraPosAdjust.x = 1024;
				camera.CameraPreviousPosAdjust.x = 1024 + previousOffset;
				auto& projection = camera.CameraPreviousViewProjUnjittered;
				projection = data.PrevInvViewMat;
				projection._13 = clipShift;
				projection._43 = clipW;
				projection._44 = 0;
				passes.Constants(render::kFrameDataSlot, camera);
				ID3D11ShaderResourceView* history[]{ geometryIn.srv.Get(), moving ? shifted.srv.Get() : motion.srv.Get(), ageIn.srv.Get(), aoIn.srv.Get() };
				ID3D11UnorderedAccessView* targets[]{ radiance.uav.Get(), frames.uav.Get(), aoOut.uav.Get() };
				context->ClearUnorderedAccessViewFloat(frames.uav.Get(), guard.data());
				context->ClearUnorderedAccessViewFloat(aoOut.uav.Get(), guard.data());
				context->CSSetShaderResources(3, 4, history);
				context->CSSetUnorderedAccessViews(0, 3, targets, nullptr);
				context->Dispatch(1, 1, 1);
				ID3D11UnorderedAccessView* release[3]{};
				context->CSSetUnorderedAccessViews(0, 3, release, nullptr);
				const auto age = frames.Read<std::uint8_t>(context.Get());
				const auto ao = aoOut.Read<std::uint16_t>(context.Get());
				const auto expect = [&](int x, int y, int count, int value) {
					const int i = y * pitch + x;
					if (age[i] != count || std::abs(int(ao[i]) - value) > 1)
						throw std::runtime_error(std::string("SSGI reprojection ") + name + " (" + std::to_string(x) + "," + std::to_string(y) +
												 ") frames " + std::to_string(age[i]) + " AO " + std::to_string(ao[i]));
					++samples;
				};
				expect(3, 3, expectedCount, moving ? 49152 : 16384);
				if (moving) {
					expect(5, 1, 1, 0);  // Previous depth lies behind the receiver.
					expect(7, 3, 1, 0);  // Motion leaves the active rectangle.
				}
			};
			probe("stationary surface", true, -24, 0, 1, 9);
			probe("moving object", true, 0, 0, 1, 2);
			// Invalid static projections fall back to raw motion, which is zero
			// here. Using their projected UV would wrongly cap the age at two.
			probe("outside frame", false, 0, 2, 1, 5);
			probe("behind camera", false, 0, 0, -1, 5);
		}
		ID3D11ShaderResourceView* empty[11]{};
		ID3D11SamplerState* none[2]{};
		context->CSSetShaderResources(0, 11, empty);
		CheckGIBounds();  // Uses the same point and linear clamp samplers.
		CheckGIHorizon();
		context->CSSetSamplers(0, 2, none);
		context->CSSetShader(nullptr, nullptr, 0);
	}

	void WorldFixture::CheckGIBounds()
	{
		using cs::shader_test::Surface;
		using namespace DirectX::PackedVector;
		using Pair = std::array<std::uint16_t, 2>;
		using Luma = std::array<std::uint16_t, 4>;
		constexpr UINT pitch = 16, width = 13, height = 11;
		constexpr auto rgb = DXGI_FORMAT_R11G11B10_FLOAT, rg = DXGI_FORMAT_R16G16_FLOAT;
		constexpr auto rgba = DXGI_FORMAT_R16G16B16A16_FLOAT;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		const auto source = [&](DXGI_FORMAT format, const auto& pixels) {
			const D3D11_SUBRESOURCE_DATA initial{ pixels.data(), UINT(pitch * sizeof(pixels[0])) };
			return Surface(device.Get(), pitch, pitch, format, 0, &initial);
		};

		// A front-facing plane at z=100 covers eight world units per full pixel.
		// Extend its geometry beyond the crop so depth cannot hide a stale tap.
		cs::features::ssgi::Constants data{};
		data.TexDim = { float(pitch), float(pitch) };
		data.RcpTexDim = { 1.f / pitch, 1.f / pitch };
		data.FrameDim = { float(width), float(height) };
		data.RcpFrameDim = { 1.f / width, 1.f / height };
		data.NDCToViewMul = { 1.04f, -.88f, 0, 0 };
		data.NDCToViewAdd = { -.52f, .44f, 0, 0 };
		data.DepthFadeRange = { 256, 512 };
		data.DepthDisocclusion = .2f;
		data.MaxAccumFrames = 16;
		data.BlurRadius = data.DistanceNormalisation = 2;
		data.GIStrength = 1;
		DirectX::XMStoreFloat4x4(&data.PrevInvViewMat, DirectX::XMMatrixIdentity());
		passes.Constants(1, data);
		render::FrameDataCB camera{};
		camera.CameraViewInverse = data.PrevInvViewMat;
		camera.CameraProj._11 = 2.f / data.NDCToViewMul.x;
		camera.CameraProj._22 = -2.f / data.NDCToViewMul.y;
		camera.CameraProj._33 = camera.CameraProj._43 = 1;
		camera.CameraProj._34 = -1;
		camera.CameraPreviousViewProjUnjittered = camera.CameraProj;
		std::vector<std::uint16_t> depth(pitch * pitch, XMConvertFloatToHalf(100));
		const D3D11_SUBRESOURCE_DATA plane{ depth.data(), UINT(pitch * sizeof(depth[0])) };
		const D3D11_SUBRESOURCE_DATA levels[]{ plane, plane, plane };
		const D3D11_TEXTURE2D_DESC desc{ pitch, pitch, 3, 1, DXGI_FORMAT_R16_FLOAT, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
		ComPtr<ID3D11Texture2D> z;
		ComPtr<ID3D11ShaderResourceView> depthView;
		Check(device->CreateTexture2D(&desc, levels, &z));
		Check(device->CreateShaderResourceView(z.Get(), nullptr, &depthView));
		const auto normal = source(rg, std::vector<Pair>(pitch * pitch, { XMConvertFloatToHalf(.5f), XMConvertFloatToHalf(.5f) }));
		const auto geometryIn = source(rgb, std::vector<XMFLOAT3PK>(pitch * pitch, XMFLOAT3PK(100, .5f, .5f)));
		const auto scene = source(rgb, std::vector<XMFLOAT3PK>(pitch * pitch, XMFLOAT3PK(1, 1, 1)));
		const auto ndc = source(DXGI_FORMAT_R32_FLOAT, std::vector<float>(pitch * pitch, .99f));
		Surface light(device.Get(), pitch, pitch, rgb, D3D11_BIND_UNORDERED_ACCESS);
		Surface frames(device.Get(), pitch, pitch, DXGI_FORMAT_R8_UNORM, D3D11_BIND_UNORDERED_ACCESS);
		Surface occlusion(device.Get(), pitch, pitch, DXGI_FORMAT_R16_UNORM, D3D11_BIND_UNORDERED_ACCESS);
		Surface luma(device.Get(), pitch, pitch, rgba, D3D11_BIND_UNORDERED_ACCESS);
		Surface chroma(device.Get(), pitch, pitch, rg, D3D11_BIND_UNORDERED_ACCESS);

		const auto run = [&](UINT quarters, const char* mode, float dx, float dy) {
			const UINT w = width * quarters / 4, h = height * quarters / 4;
			camera.CameraPreviousPosAdjust = { -8 * dx, 8 * dy, 0, 0 };
			passes.Constants(render::kFrameDataSlot, camera);
			const auto motion = source(rg, std::vector<Pair>(pitch * pitch, { XMConvertFloatToHalf(dx / width), XMConvertFloatToHalf(dy / height) }));
			std::vector<std::uint8_t> ages(pitch * pitch, 14);
			std::vector<std::uint16_t> ao(pitch * pitch, 49152);
			std::vector<Luma> y(pitch * pitch, { XMConvertFloatToHalf(32), 0, 0, 0 });
			std::vector<Pair> c(pitch * pitch, { XMConvertFloatToHalf(-8), XMConvertFloatToHalf(4) });
			for (UINT row = 0; row < h; ++row) {
				for (UINT col = 0; col < w; ++col) {
					const auto i = row * pitch + col;
					ages[i] = 8;
					ao[i] = 16384;
					y[i][0] = XMConvertFloatToHalf(i == 0 ? 2.f : 1.f);
					c[i] = { XMConvertFloatToHalf(.25f), XMConvertFloatToHalf(-.125f) };
				}
			}
			const auto ageIn = source(DXGI_FORMAT_R8_UNORM, ages);
			const auto aoIn = source(DXGI_FORMAT_R16_UNORM, ao);
			const auto yIn = source(rgba, y);
			const auto cIn = source(rg, c);
			for (int pass = 0; pass < 3; ++pass) {
				const bool history = pass == 0, temporal = pass != 2;
				const char* name = history ? "SSGI_HISTORY" : "SSGI_BLUR";
				cs::shader_test::Defines flags{ { name, "" }, { "GI", "" } };
				if (mode)
					flags.emplace_back(mode, "");
				if (temporal)
					flags.emplace_back("TEMPORAL_DENOISER", "");
				const auto shader = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Working.cs.hlsl", "main", flags);
				ID3D11ShaderResourceView* historyInputs[]{ scene.srv.Get(), depthView.Get(), normal.srv.Get(), geometryIn.srv.Get(), motion.srv.Get(), ageIn.srv.Get(), aoIn.srv.Get(), yIn.srv.Get(), cIn.srv.Get(), nullptr, ndc.srv.Get() };
				ID3D11ShaderResourceView* blurInputs[]{ depthView.Get(), normal.srv.Get(), ageIn.srv.Get(), yIn.srv.Get(), cIn.srv.Get() };
				ID3D11UnorderedAccessView* historyOutputs[]{ light.uav.Get(), frames.uav.Get(), occlusion.uav.Get(), luma.uav.Get(), chroma.uav.Get() };
				ID3D11UnorderedAccessView* blurOutputs[]{ frames.uav.Get(), luma.uav.Get(), chroma.uav.Get() };
				constexpr Pixel guard{ 16, 8, 4, 1 };
				for (auto* view : historyOutputs)
					context->ClearUnorderedAccessViewFloat(view, guard.data());
				context->CSSetShaderResources(0, history ? 11 : 5, history ? historyInputs : blurInputs);
				context->CSSetUnorderedAccessViews(0, history ? 5 : 3, history ? historyOutputs : blurOutputs, nullptr);
				context->CSSetShader(shader.Get(), nullptr, 0);
				context->Dispatch(2, 2, 1);
				ID3D11ShaderResourceView* empty[11]{};
				ID3D11UnorderedAccessView* release[5]{};
				context->CSSetShaderResources(0, 11, empty);
				context->CSSetUnorderedAccessViews(0, 5, release, nullptr);

				const auto age = frames.Read<std::uint8_t>(context.Get());
				const auto mask = occlusion.Read<std::uint16_t>(context.Get());
				const auto colors = luma.Read<Luma>(context.Get());
				const auto hues = chroma.Read<Pair>(context.Get());
				// At (0,0) only Poisson taps 0 and 7 project onto the plane.
				// Both see unit luma, while the centre has luma two.
				const auto gaussian = [](float r) { return std::exp(-.66f * r * r); };
				const float scaleX = quarters == 3 ? float(w) / width : quarters * .25f;
				const float scaleY = quarters == 3 ? float(h) / height : quarters * .25f;
				const float corner = history ? 1.f + (1.f - dx * scaleX) * (1.f - dy * scaleY) :
				                               1.f + 1.f / (1.f + gaussian(.6461146f) + gaussian(.8346850f));
				for (UINT i = 0; i < pitch * pitch; ++i) {
					const bool active = i % pitch < w && i / pitch < h;
					const float value = XMConvertHalfToFloat(colors[i][0]);
					const float co = XMConvertHalfToFloat(hues[i][0]), cg = XMConvertHalfToFloat(hues[i][1]);
					bool valid = value == guard[0] && co == guard[0] && cg == guard[1];
					if (active) {
						valid = std::abs(co - .25f) < .001f && std::abs(cg + .125f) < .001f;
						if (i == 0)
							valid &= std::abs(value - corner) < .002f;
						else if (history)
							valid &= std::abs(value - 1) < .001f;
						else
							valid &= value >= .999f && value < 2;
					}
					if (!valid || age[i] != (active && temporal ? (history ? 9 : 8) : 255) ||
						std::abs(int(mask[i]) - (active && history ? 16384 : 65535)) > 1)
						throw std::runtime_error(std::string(name) + (temporal ? " temporal " : " spatial ") + (mode ? mode : "full") +
												 " crop (" + std::to_string(i % pitch) + "," + std::to_string(i / pitch) + ") frames " + std::to_string(age[i]) +
												 " AO " + std::to_string(mask[i]) + " luma " + std::to_string(value));
					++samples;
				}
			}
		};
		// Half a working pixel of motion crosses both fractional edges at half
		// scale and the bottom edge at quarter scale. Keep full and 3/4 as controls.
		run(2, "HALF_RES", 1, 1);
		run(1, "QUARTER_RES", 0, 2);
		run(3, "THREE_QUARTER_RES", .25f, .25f);
		run(4, nullptr, .25f, .25f);
	}

	void WorldFixture::CheckGIHorizon()
	{
		using cs::shader_test::Surface;
		using DirectX::PackedVector::XMConvertFloatToHalf;
		constexpr UINT pitch = 32, rows = 33, width = 16;
		const cs::shader_test::Passes passes{ device.Get(), context.Get() };
		const auto shader = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Preset.cs.hlsl", "main", { { "THREE_QUARTER_RES", "" } });

		// Crop the projection to a 16 x 16 patch of a 2560 x 1440 view.
		// One slice and one step isolate the two near taps on a road tilted by ten degrees.
		cs::features::ssgi::Constants data{};
		data.TexDim = { pitch, rows };
		data.RcpTexDim = { 1.f / pitch, 1.f / rows };
		data.FrameDim = { width, width };
		data.RcpFrameDim = { 1.f / width, 1.f / width };
		data.NDCToViewMul = { 1.678199f * width / 2560, -.943987f * width / 1440, 0, 0 };
		data.NDCToViewAdd = { 1.678199f * (592.f / 2560 - .5f), -.943987f * (680.f / 1440 - .5f), 0, 0 };
		data.DepthFadeRange = { 1024, 2048 };
		data.NumSlices = data.NumSteps = 1;
		data.EffectRadius = 128;
		data.AORadius = 1;
		data.Thickness = 32;
		passes.Constants(1, data);
		passes.Constants(render::kSharedDataSlot, render::SharedDataCB{});
		cs::features::ssgi::ConsumerCB consumer{};
		consumer.ComplexAO = consumer.SourceMip = 1;

		const auto field = [&](std::uint8_t x, std::uint8_t y) {
			const std::vector<std::array<std::uint8_t, 2>> values(pitch * rows, { x, y });
			const D3D11_SUBRESOURCE_DATA initial{ values.data(), pitch * 2 };
			return Surface(device.Get(), pitch, rows, DXGI_FORMAT_R8G8_UNORM, 0, &initial);
		};
		// Depth and packed normals use two bytes per texel, radiance uses four.
		const auto pyramid = [&](DXGI_FORMAT format, const void* high, const void* low, UINT size = 2, const void* quarter = nullptr) {
			const D3D11_SUBRESOURCE_DATA levels[]{ { high, pitch * size }, { low, pitch / 2 * size }, { quarter, pitch / 4 * size } };
			const D3D11_TEXTURE2D_DESC desc{ pitch, rows, quarter ? 3u : 2u, 1, format, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
			ComPtr<ID3D11Texture2D> texture;
			ComPtr<ID3D11ShaderResourceView> view;
			Check(device->CreateTexture2D(&desc, levels, &texture));
			Check(device->CreateShaderResourceView(texture.Get(), nullptr, &view));
			return view;
		};
		using PackedNormal = std::array<std::uint8_t, 2>;
		const std::vector<PackedNormal> fine(pitch * rows, { 128, 19 });
		std::vector<PackedNormal> coarse(pitch / 2 * (rows / 2), { 128, 19 });
		std::fill_n(coarse.begin() + 2 * (pitch / 2), pitch / 2, PackedNormal{ 128, 236 });
		const auto normal = pyramid(DXGI_FORMAT_R8G8_UNORM, fine.data(), coarse.data());
		Surface ao(device.Get(), pitch, rows, DXGI_FORMAT_R16_UNORM, D3D11_BIND_UNORDERED_ACCESS);
		Surface luma(device.Get(), pitch, rows, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
		Surface chroma(device.Get(), pitch, rows, DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
		Surface previousGeo(device.Get(), pitch, rows, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
		const auto dispatch = [&](ID3D11ComputeShader* kernel, ID3D11ShaderResourceView* z, ID3D11ShaderResourceView* surface,
								  ID3D11ShaderResourceView* pattern, ID3D11ShaderResourceView* light) {
			passes.Constants(render::kSsgiConsumerSlot.first, consumer);
			ID3D11ShaderResourceView* inputs[]{ z, nullptr, light, pattern, nullptr, nullptr, nullptr, nullptr, surface };
			ID3D11UnorderedAccessView* outputs[]{ ao.uav.Get(), luma.uav.Get(), chroma.uav.Get(), nullptr, previousGeo.uav.Get() };
			context->CSSetShaderResources(0, 9, inputs);
			context->CSSetUnorderedAccessViews(0, 5, outputs, nullptr);
			context->CSSetShader(kernel, nullptr, 0);
			context->Dispatch(2, 2, 1);
			ID3D11ShaderResourceView* empty[9]{};
			ID3D11UnorderedAccessView* release[5]{};
			context->CSSetShaderResources(0, 9, empty);
			context->CSSetUnorderedAccessViews(0, 5, release, nullptr);
		};
		const auto probe = [&](const char* name, UINT y, float above, float centre, float below, UINT sectors, std::uint8_t direction = 6, std::uint8_t jitter = 3) {
			const auto noise = field(direction, jitter);
			std::vector<std::uint16_t> depth(pitch * rows), half(pitch / 2 * (rows / 2)), quarter(pitch / 4 * (rows / 4));
			const UINT row = (2 * y + 1) * 2 / 3;
			depth[row * pitch + 8] = XMConvertFloatToHalf(848);
			const UINT step = 1u << consumer.SourceMip;
			auto& mip = step == 2 ? half : quarter;
			auto dst = mip.begin() + (row / step - 1) * (pitch / step);
			for (float value : { above, centre, below })
				dst = std::fill_n(dst, pitch / step, XMConvertFloatToHalf(value));
			const auto view = pyramid(DXGI_FORMAT_R16_FLOAT, depth.data(), half.data(), 2, step == 4 ? quarter.data() : nullptr);
			dispatch(shader.Get(), view.Get(), normal.Get(), noise.srv.Get(), nullptr);
			const auto value = ao.Read<std::uint16_t>(context.Get())[y * pitch + 6];
			// Distance weights take less than one sector off the two near hits.
			const float covered = value * (32.f / 65535.f);
			if (sectors == 0 ? value != 0 : covered <= sectors - 1.f || covered > sectors)
				throw std::runtime_error(std::string("Preset AO ") + name + " sectors " + std::to_string(covered));
			++samples;
		};
		// The right ray crosses row 8.54. Its true depth is 847.8. The nearest
		// mip centre reads 846 and wrongly blocks eleven of thirty-two sectors.
		probe("sloped surface", 6, 853.5f, 846, 839, 0);
		probe("silhouette", 6, 1500, 846, 839, 16);
		probe("cropped edge", 11, 848, 848, 780, 0);
		probe("foreground bleed", 6, 748, 848, 848, 0);
		probe("background bleed", 6, 946, 846, 839, 16);
		// At y=8.03 the generated depth cell starts at 8 even on a 33-row
		// allocation. Multiplying the UV by the truncated mip height selects row 3.
		probe("odd height", 6, 1500, 846, 846, 26, 30);
		// At mip 2 the same plane has neighbours at y=6 and y=10.
		// Using the nearest depth of 842.5 would block fifteen sectors.
		consumer.SourceMip = 2;
		probe("coarse slope", 6, 857, 842.5f, 829, 0);
		probe("coarse step", 6, 1500, 846, 846, 26, 30);
		consumer.SourceMip = 1;
		data.Thickness = 0;
		passes.Constants(1, data);
		probe("zero thickness", 6, 1500, 846, 839, 0);
		data.Thickness = 32;
		passes.Constants(1, data);
		consumer.RejectSelf = 1;
		probe("receiver rejection", 6, 1500, 846, 839, 0);
		// The same y=8.03 ray occupies row 3 of the reduced normal mip.
		// Row 2 faces the other way and must not count as a crossing wall.
		probe("odd normal", 6, 1500, 846, 846, 0, 30);
		probe("crossing wall", 6, 846, 1500, 1500, 27, 38);

		// At the same odd edge the radiance and normal pyramids also
		// start at working resolution. Put a single emitter on row 3.
		using DirectX::PackedVector::XMFLOAT3PK;
		const auto indirect = passes.Compute(shaderRoot, "FO4/ScreenSpaceGI/Preset.cs.hlsl", "main", { { "THREE_QUARTER_RES", "" }, { "GI", "" } });
		const auto noise = field(30, 3);
		data.GIRadius = 1;
		data.GISaturation = 1;
		passes.Constants(1, data);
		const auto emitter = [&](UINT depthRow, UINT normalRow, UINT lightRow, bool visible,
								 PackedNormal donor = { 128, 236 }, bool red = false, float sourceDepth = 846.f) {
			std::vector<std::uint16_t> depth(pitch * rows);
			depth[8 * pitch + 8] = XMConvertFloatToHalf(848);
			constexpr UINT stride = pitch / 2, cells = stride * (rows / 2);
			std::vector<std::uint16_t> mip(cells, XMConvertFloatToHalf(1500));
			std::fill_n(mip.begin() + depthRow * stride, stride, XMConvertFloatToHalf(sourceDepth));
			std::vector<PackedNormal> direction(cells, { 128, 19 });
			std::fill_n(direction.begin() + normalRow * stride, stride, donor);
			std::vector<XMFLOAT3PK> black(pitch * rows, XMFLOAT3PK(0, 0, 0)), color(cells, XMFLOAT3PK(0, 0, 0));
			std::fill_n(color.begin() + lightRow * stride, stride, red ? XMFLOAT3PK(1, 0, 0) : XMFLOAT3PK(1, 1, 1));
			const auto depths = pyramid(DXGI_FORMAT_R16_FLOAT, depth.data(), mip.data());
			const auto normals = pyramid(DXGI_FORMAT_R8G8_UNORM, fine.data(), direction.data());
			const auto lights = pyramid(DXGI_FORMAT_R11G11B10_FLOAT, black.data(), color.data(), 4);
			dispatch(indirect.Get(), depths.Get(), normals.Get(), noise.srv.Get(), lights.Get());
			const auto y = luma.Read<std::array<std::uint16_t, 4>>(context.Get())[6 * pitch + 6][0];
			const float value = DirectX::PackedVector::XMConvertHalfToFloat(y);
			if (!std::isfinite(value) || (visible ? value <= 0.f : value != 0.f))
				throw std::runtime_error("Preset GI odd edge " + std::to_string(depthRow) + "/" + std::to_string(normalRow) + "/" +
										 std::to_string(lightRow) + " luma " + std::to_string(value));
			// With unit saturation, red has Co = 2Y and Cg = -Y. White stays neutral.
			const auto channels = chroma.Read<std::array<std::uint16_t, 2>>(context.Get())[6 * pitch + 6];
			const float co = DirectX::PackedVector::XMConvertHalfToFloat(channels[0]);
			const float cg = DirectX::PackedVector::XMConvertHalfToFloat(channels[1]);
			const float expected = red ? value : 0.f;
			const float tolerance = std::max(1e-6f, .002f * value);
			if (!std::isfinite(co) || !std::isfinite(cg) || std::abs(co - 2 * expected) > tolerance || std::abs(cg + expected) > tolerance)
				throw std::runtime_error("Preset GI emitter chroma " + std::to_string(co) + "/" + std::to_string(cg));
			++samples;
			return value;
		};
		const float grazing = emitter(4, 3, 3, true);
		emitter(3, 3, 3, false);
		emitter(4, 2, 3, false);
		emitter(4, 3, 2, false);

		// The same sample sees the same depth, footprint and receiver. Rotate
		// only the emitter normal. Its projected area scales all colour channels.
		const float oblique = emitter(4, 3, 3, true, { 142, 236 });
		const float red = emitter(4, 3, 3, true, { 142, 236 }, true);
		const float redGrazing = emitter(4, 3, 3, true, { 128, 236 }, true);
		// Rotate the same emitter away from the receiver. At depth 848 the
		// incident ray is (0.62180, 0.37376, 0.68823). Its opposite is visible
		// to the camera and decodes from { 175, 156 } with a cosine of 0.99995.
		emitter(4, 3, 3, false, { 128, 19 }, true);
		const float headOn = emitter(4, 3, 3, true, { 175, 156 }, false, 848.f);
		const float tilted = emitter(4, 3, 3, true, { 128, 236 }, false, 848.f);
		data.GISaturation = 0;
		if (std::abs(tilted / headOn - .48694f / .99995f) > .002f)
			throw std::runtime_error("Preset GI face-on emitter " + std::to_string(tilted / headOn));

		// At depth 846 the incident ray is (0.74082, 0.16110, -0.65209).
		// The two decoded normals give source cosines 0.05257 and 0.23081.
		constexpr float ratio = .05257f / .23081f;
		if (std::abs(grazing / oblique - ratio) > .002f || std::abs(redGrazing / red - ratio) > .002f ||
			std::abs(red / oblique - .25f) > .001f)
			throw std::runtime_error("Preset GI source angle " + std::to_string(grazing / oblique) + " red " +
									 std::to_string(redGrazing / red) + " red to white " + std::to_string(red / oblique));

		// A longer ray leaves the fine end of the search and hits y=8.13.
		// The truncated hardware mip sees 1500 instead of the occluder at 840.
		consumer.RejectSelf = 0;
		data.FrameDim.x = pitch;
		data.RcpFrameDim.x = 1.f / pitch;
		data.NDCToViewMul.x = 1.678199f * pitch / 2560;
		passes.Constants(1, data);
		probe("distant silhouette", 6, 1500, 840, 840, 3, 2, 75);

		// The prefilters dispatch whole working pixels. An odd crop can end
		// halfway through the next cell even with a 16-aligned allocation.
		constexpr UINT size = 80;
		data.TexDim = { size, size };
		data.RcpTexDim = { 1.f / size, 1.f / size };
		const auto edge = [&](const char* mode, UINT divisor) {
			const auto kernel = passes.Compute(shaderRoot, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "PresetGrid.hlsl", "ProbeEdge", { { mode, "" } });
			for (UINT extent : { 64u, 65u, 67u }) {
				data.FrameDim = { float(extent), float(extent) };
				passes.Constants(1, data);
				const UINT last = extent / divisor - 1;
				std::vector<XMFLOAT3PK> cells(size * size, XMFLOAT3PK(8, 8, 8));
				cells[last * size + last] = XMFLOAT3PK(1, 1, 1);
				const D3D11_SUBRESOURCE_DATA initial{ cells.data(), size * sizeof(XMFLOAT3PK) };
				Surface lights(device.Get(), size, size, DXGI_FORMAT_R11G11B10_FLOAT, 0, &initial);
				dispatch(kernel.Get(), nullptr, nullptr, nullptr, lights.srv.Get());
				const auto result = luma.Read<std::array<std::uint16_t, 4>>(context.Get()).front()[0];
				if (result != XMConvertFloatToHalf(1))
					throw std::runtime_error(std::string("Preset GI sampled outside ") + mode + " crop " + std::to_string(extent) +
											 " with luma " + std::to_string(DirectX::PackedVector::XMConvertHalfToFloat(result)));
				++samples;
			}
		};
		edge("HALF_RES", 2);
		edge("QUARTER_RES", 4);
	}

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

	void CheckCloudMaterial(WorldFixture& test)
	{
		test.EffectCamera();
		test.input = {};
		test.input.color = { .5f, .5f, .5f, 1 };
		test.input.fade = .5f;
		test.host = {};
		test.features = {};
		test.frame = {};
		test.frame.BufferDim = { 1, 1, 1, 1 };
		test.frame.SunDirection = { 0, 0, 1, 0 };
		test.frame.DirLightColor = { 1, 1, 1, 0 };
		test.frame.HasDirectionalShadows = 1;
		test.draw = {};
		test.draw.ExtraShaderDescriptor = forward::kInWorld;
		auto& lighting = test.features.linearLightingSettings;
		lighting.directionalLightMult = lighting.ambientMult = lighting.effectLightingMult = 1;
		test.Bind({ "PROBE_EFFECT_CLOUDS", "LIGHTING", "EFFECTS11_MATERIALS", "CLOUD_SHADOWS",
			"NORMALS", "TEXTURE", "FALLOFF", "ENVMAP", "SKYLIGHTING", "IBL" });
		test.Texture(render::kCloudShadowsSlot.first, { 1 }, true);

		// Channels measure the light, a half-lit base, the unlit scale and preset ownership.
		test.host.PresetMaterials = 1;
		test.features.cloudShadowsSettings.Opacity = .5f;
		test.Expect("Cloud handoff", { .5f, .5f, .5f, 0 });
		test.host.PresetCloudShadows = 1;
		test.Expect("Half-visible preset sun", { .25f, .625f, 1, 1 });
		test.features.cloudShadowsSettings.Opacity = 1;
		test.Expect("Occluded preset sun", { 0, .5f, 1, 1 });
		test.Texture(render::kCloudShadowsSlot.first, { 0 }, true);
		test.Expect("Unobstructed preset sun", { .5f, .75f, 1, 1 });
		test.Texture(render::kCloudShadowsSlot.first, { 1 }, true);
		test.features.cloudShadowsSettings.Opacity = 0;
		test.Expect("Zero preset opacity", { .5f, .75f, 1, 0 });
		test.features.cloudShadowsSettings.Opacity = .5f;
		test.host.PresetMaterials = 0;
		test.Expect("Effect material processing off", { .5f, .5f, .5f, 0 });
		test.host.PresetMaterials = 1;
		test.draw.ExtraShaderDescriptor = 0;
		test.Expect("Outside the world", { 1, 1, 1, 0 });
		test.draw.ExtraShaderDescriptor = forward::kInWorld;
		test.frame.HasDirectionalShadows = 0;
		test.Expect("Directional shadows unavailable", { .5f, .75f, 1, 1 });
		test.frame.HasDirectionalShadows = 1;
		constexpr float ambient = 1.f / .28209479f;
		test.frame.AmbientSHR.x = test.frame.AmbientSHG.x = test.frame.AmbientSHB.x = ambient;
		test.Expect("Clouds leave the ambient share", { .375f, .6875f, 1, 1 });
		test.frame.AmbientSHR = test.frame.AmbientSHG = test.frame.AmbientSHB = {};
		test.Bind({ "PROBE_EFFECT_CLOUDS", "LIGHTING", "EFFECTS11_MATERIALS", "CLOUD_SHADOWS",
			"NORMALS", "TEXTURE", "FALLOFF", "ENVMAP", "PARTICLES" });
		test.Expect("Particle excluded", { .5f, .5f, .5f, 0 });
		test.Bind({ "PROBE_EFFECT_CLOUDS", "LIGHTING", "EFFECTS11_MATERIALS", "CLOUD_SHADOWS",
			"NORMALS", "TEXTURE", "FALLOFF" });
		test.Expect("No environment map", { .5f, .5f, .5f, 0 });
		test.Bind({ "PROBE_EFFECT_CLOUDS", "LIGHTING", "EFFECTS11_MATERIALS", "CLOUD_SHADOWS",
			"NORMALS", "TEXTURE", "FALLOFF", "ENVMAP", "VC" });
		test.Expect("Vertex colour excluded", { .5f, .5f, .5f, 0 });
		test.Bind({ "PROBE_EFFECT_CLOUDS", "LIGHTING", "EFFECTS11_MATERIALS", "CLOUD_SHADOWS",
			"NORMALS", "TEXTURE", "FALLOFF", "ENVMAP", "ADDBLEND" });
		test.Expect("Additive excluded", { .5f, .5f, .5f, 0 });

		// Isolate the live predicate without requiring the other effects' resources.
		test.input.mode = 1;
		test.Bind({ "PROBE_EFFECT_CLOUDS", "LIGHTING", "EFFECTS11_MATERIALS", "CLOUD_SHADOWS",
			"NORMALS", "TEXTURE", "FALLOFF", "ENVMAP", "IBL", "SKYLIGHTING", "VOLUMETRIC_SHADOWS", "TERRAIN_SHADOWS" });
		test.Expect("Other consumers inactive", { 1, 0, 0, 1 });
		test.features.iblSettings.EnableIBL = 1;
		test.Expect("IBL active", { 0, 0, 0, 1 });
		test.features.iblSettings.EnableIBL = 0;
		test.host.EnabledSkylighting = 3;
		test.Expect("Skylighting active", { 0, 0, 0, 1 });
		test.host.EnabledSkylighting = 0;
		test.features.terraOccSettings.EnableTerrainShadow = 1;
		test.Expect("Terrain active", { 0, 0, 0, 1 });
		test.features.terraOccSettings.EnableTerrainShadow = 0;
		test.host.EnabledVolumetricShadows = 1;
		test.Expect("Volumetric shadows active", { 0, 0, 0, 1 });
		test.host.EnabledVolumetricShadows = 0;
		test.Expect("Clouds alone again", { 1, 0, 0, 1 });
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
	CheckCloudMaterial(test);
	CheckVolumetricFog(test);
	test.CheckContactShadow();
	test.CheckGIPrepare();
	test.CheckGIResolve(0, "THREE_QUARTER_RES");
	test.CheckGIResolve(1, "HALF_RES");
	test.CheckGIResolve(2, "QUARTER_RES");
	test.CheckGIFilter();
	test.CheckGIPyramid(4, nullptr);
	test.CheckGIPyramid(3, "THREE_QUARTER_RES");
	test.CheckGIPyramid(2, "HALF_RES");
	test.CheckGIPyramid(1, "QUARTER_RES");
	test.CheckGIHistory();
	test.CheckCinematic();
	test.CheckAlbedo();
	CheckBorders(root);
	CheckRays(root);
	std::printf("World shader WARP checks passed (%d samples)\n", test.samples);
	return 0;
} catch (const std::exception& e) {
	std::fprintf(stderr, "%s\n", e.what());
	return 1;
}
