#include "PostProcessingValues.h"
#include "Render/SharedDataLayout.h"
#include "ShaderPass.h"

#include <DirectXPackedVector.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
	using cs::shader_test::ComPtr;
	using cs::shader_test::Defines;
	using cs::shader_test::Passes;
	using cs::shader_test::Surface;
	using cs::shader_test::Verify;
	using Pixel = std::array<float, 4>;
	using Samples = std::vector<float>;
	using Path = std::filesystem::path;

	// Last tile is partial in both axes in the motion and depth-of-field grids.
	constexpr UINT w = 79, h = 59;
	constexpr Pixel screen{ w, h, 1.0f / w, 1.0f / h };
	constexpr Pixel poison{ -8192, -8192, -8192, -8192 };

	void Expect(float actual, float expected, float tolerance, const char* label)
	{
		if (std::abs(actual - expected) > tolerance)
			throw std::runtime_error(std::string(label) + " got " + std::to_string(actual) + ", expected " + std::to_string(expected));
	}

	using Bindings = std::initializer_list<std::pair<UINT, const Surface*>>;
	struct Capture
	{
		std::string label;
		Samples values;
	};

	struct CameraTest
	{
		Path root;
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> ctx;
		ComPtr<ID3D11SamplerState> linear, point, mirror;
		std::map<std::string, ComPtr<ID3D11ComputeShader>> shaders;
		std::vector<Capture> images;

		explicit CameraTest(const Path& path) :
			root(path)
		{
			Verify(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
				D3D11_SDK_VERSION, &device, nullptr, &ctx));
			D3D11_SAMPLER_DESC desc{};
			desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR;
			desc.MaxAnisotropy = 1;
			desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
			desc.MaxLOD = D3D11_FLOAT32_MAX;
			Verify(device->CreateSamplerState(&desc, &mirror));
			desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			Verify(device->CreateSamplerState(&desc, &linear));
			desc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
			Verify(device->CreateSamplerState(&desc, &point));
		}

		Passes Commands() const
		{
			return { device.Get(), ctx.Get() };
		}

		static void Frame(const Passes& commands, UINT number = 0)
		{
			struct
			{
				cs::render::SharedDataCB data{};
				Pixel loadedArea{};  // Tail of the current Skyrim header.
			} frame;
			frame.data.CameraData = { 1400, 70, 1330, 98000 };
			frame.data.BufferDim = { w, h, screen[2], screen[3] };
			frame.data.FrameCount = number;
			commands.Constants(5, frame);
		}

		Surface Source(const auto& sample, UINT width = w, UINT height = h) const
		{
			using T = decltype(sample(0u, 0u));
			std::vector<T> data;
			for (UINT y = 0; y < height; ++y)
				for (UINT x = 0; x < width; ++x)
					data.push_back(sample(x, y));
			constexpr auto format = sizeof(T) == sizeof(Pixel) ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32_FLOAT;
			D3D11_SUBRESOURCE_DATA init{ data.data(), width * UINT(sizeof(T)) };
			return { device.Get(), width, height, format, 0, &init };
		}

		Surface Target(UINT width = w, UINT height = h, UINT channels = 4, bool raster = false) const
		{
			const auto format = channels == 4 ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R16_FLOAT;
			return { device.Get(), width, height, format, static_cast<UINT>(raster ? D3D11_BIND_RENDER_TARGET : D3D11_BIND_UNORDERED_ACCESS) };
		}

		Samples Read(const Surface& surface, std::string label)
		{
			D3D11_TEXTURE2D_DESC desc{};
			surface.texture->GetDesc(&desc);
			Samples values;
			if (desc.Format == DXGI_FORMAT_R16_FLOAT) {
				for (const auto value : surface.Read<std::uint16_t>(ctx.Get()))
					values.push_back(DirectX::PackedVector::XMConvertHalfToFloat(value));
			} else {
				for (const auto& pixel : surface.Read<std::array<std::uint16_t, 4>>(ctx.Get()))
					for (const auto value : pixel)
						values.push_back(DirectX::PackedVector::XMConvertHalfToFloat(value));
			}
			for (float value : values)
				if (!std::isfinite(value) || value == poison[0])
					throw std::runtime_error(label + " invalid or unwritten output");
			images.push_back({ std::move(label), values });
			return values;
		}

		Samples Run(const char* name, Bindings inputs, Bindings outputs, const char* rings = nullptr, ID3D11ShaderResourceView* aperture = nullptr)
		{
			const bool motion = std::string_view(name).starts_with("MotionBlur/");
			const std::string label = std::string(name) + (rings ? rings : "");
			auto& shader = shaders[label];
			if (!shader) {
				Defines defines;
				if (rings)
					defines.emplace_back("GATHER_RING_COUNT", rings);
				const Path file = motion ? name : "DoF/dof.cs.hlsl";
				shader = Commands().Compute(root, Path("PostProcessing") / file, motion ? "main" : name, defines);
			}
			ID3D11ShaderResourceView* srvs[20]{};
			srvs[19] = aperture;
			ID3D11UnorderedAccessView* uavs[4]{};
			for (const auto& [slot, s] : inputs)
				srvs[slot] = s ? s->srv.Get() : nullptr;
			for (const auto& [slot, s] : outputs) {
				uavs[slot] = s->uav.Get();
				ctx->ClearUnorderedAccessViewFloat(uavs[slot], poison.data());
			}
			ctx->CSSetShader(shader.Get(), nullptr, 0);
			ctx->CSSetShaderResources(0, 20, srvs);
			ctx->CSSetUnorderedAccessViews(0, 4, uavs, nullptr);
			const auto& dst = *outputs.begin()->second;
			ctx->Dispatch((dst.width + 7) / 8, (dst.height + 7) / 8, 1);
			std::fill_n(srvs, 20, nullptr);
			std::fill_n(uavs, 4, nullptr);
			ctx->CSSetShaderResources(0, 20, srvs);
			ctx->CSSetUnorderedAccessViews(0, 4, uavs, nullptr);
			for (const auto& [slot, s] : outputs)
				if (s != &dst)
					Read(*s, label + " u" + std::to_string(slot));
			return Read(dst, label);
		}

		void Lens()
		{
			ComPtr<ID3D11DeviceContext> deferred;
			Verify(device->CreateDeferredContext(0, &deferred));
			const Passes commands{ device.Get(), deferred.Get() };
			const auto lens = commands.Pixel(root, "PostProcessing/Camera/camera.ps.hlsl");
			const auto finish = commands.Pixel(root, "PostProcessing/Camera/camera_finish.ps.hlsl");
			constexpr float aspect = float(w) / h;
			const auto radius = .5f * std::sqrt(1 + aspect * aspect);
			struct
			{
				Pixel dimensions, optics, fringe, softness, grain;
			} camera{ screen, { 0, aspect, radius, 90 } };
			const auto dst = Target(w, h, 4, true);
			const auto draw = [&](const Surface& source, ID3D11PixelShader* ps, const char* label, UINT frame = 0) {
				commands.Triangle(root);
				Frame(commands, frame);
				commands.Constants(1, camera);
				deferred->ClearRenderTargetView(dst.rtv.Get(), poison.data());
				deferred->PSSetSamplers(0, 1, linear.GetAddressOf());
				commands.Draw(ps, dst, source.srv.Get());
				ComPtr<ID3D11CommandList> list;
				Verify(deferred->FinishCommandList(FALSE, &list));
				ctx->ExecuteCommandList(list.Get(), TRUE);
				return Read(dst, label);
			};
			const auto ramp = Source([](UINT x, UINT y) {
				const float u = (x + .5f) / w;
				return Pixel{ u, (y + .5f) / h, u, 0 };
			});
			// A linear ramp turns every channel into a direct UV measurement.
			for (float strength : { 0.f, .3f, -.35f }) {
				camera.optics[0] = strength;
				camera.fringe = strength ? Pixel{ 3, -2, -4, 2 } : Pixel{};
				const auto result = draw(ramp, lens.Get(), "Camera lens");
				for (UINT y = 0; y < h; ++y) {
					for (UINT x = 0; x < w; ++x) {
						const float dx = (x + .5f) / w - .5f, dy = (y + .5f) / h - .5f;
						const float r2 = (dx * dx * aspect * aspect + dy * dy) / (radius * radius);
						const float scale = std::min(1.f, 1 - strength) / (1 - strength * r2);
						const auto p = (y * w + x) * 4;
						for (UINT c = 0; c < 3; ++c) {
							const float offset = (c == 1 ? dy : dx) * (scale + camera.fringe[c] * r2 * .003f);
							const float edge = .5f / (c == 1 ? h : w);
							// One half-float step, plus the linear sampler's 8-bit fractional coordinate.
							Expect(result[p + c], std::clamp(.5f + offset, edge, 1 - edge), .0006f, "Camera UV");
						}
						Expect(result[p + 3], 1, 0, "Camera alpha");
					}
				}
			}
			const auto impulse = Source([](UINT x, UINT y) {
				return Pixel{ x == 3 && y == 3 ? 4.f : 0.f, .5f, -.25f, 0 };
			});
			camera.softness = { 12, 1, 1, 0 };
			const auto soft = draw(impulse, finish.Get(), "Camera softness");
			if (soft[(3 * w + 3) * 4] >= 4 || soft[(3 * w + 4) * 4] <= 0)
				throw std::runtime_error("Camera softness did not spread the highlight");
			for (size_t i = 0; i < soft.size(); i += 4) {
				Expect(soft[i + 1], .5f, 0, "Camera constant");
				Expect(soft[i + 2], 0, 0, "Camera negative");
			}
			camera.softness = {};
			camera.grain = { 1, 0, .15f, 0 };
			const auto grey = Source([](UINT, UINT) { return Pixel{ .5f, .5f, .5f, 1 }; });
			const auto grain = draw(grey, finish.Get(), "Camera grain", 7);
			if (grain != draw(grey, finish.Get(), "Camera grain wrap", 4103) ||
				grain == draw(grey, finish.Get(), "Camera grain next", 8))
				throw std::runtime_error("Camera grain period or frame constant");
			for (size_t i = 0; i < grain.size(); i += 4) {
				Expect(grain[i], grain[i + 1], 0, "Camera monochrome green");
				Expect(grain[i], grain[i + 2], 0, "Camera monochrome blue");
			}
			camera.grain[1] = 1;
			if (grain == draw(grey, finish.Get(), "Camera colour grain", 7))
				throw std::runtime_error("Camera grain colour did not change");
		}

		void Aspect()
		{
			const auto pass = Commands();
			pass.Triangle(root);
			const auto lens = pass.Pixel(root, "PostProcessing/Camera/camera.ps.hlsl");
			ctx->PSSetSamplers(0, 1, linear.GetAddressOf());
			for (const auto [width, height] : { std::pair{ 319u, 37u }, { 37u, 319u } }) {
				const auto ramp = Source([&](UINT x, UINT y) {
					return Pixel{ (x + .5f) / width, (y + .5f) / height, 0, 1 };
				},
					width, height);
				const auto dst = Target(width, height, 4, true);
				const float ratio = float(width) / height;
				const float radius = .5f * std::sqrt(1 + ratio * ratio);
				for (float fov : { 20.f, 155.f }) {
					const Pixel size{ float(width), float(height), 1.f / width, 1.f / height };
					pass.Constants(1, std::array<Pixel, 5>{ size, Pixel{ .4f, ratio, radius, fov } });
					pass.Draw(lens.Get(), dst, ramp.srv.Get());
					const auto frame = Read(dst, "Camera aspect");
					const float strength = std::min(.75f, .4f * std::tan(fov * std::numbers::pi_v<float> / 360));
					for (UINT y = 0; y < height; ++y)
						for (UINT x = 0; x < width; ++x) {
							const float dx = (x + .5f) / width - .5f, dy = (y + .5f) / height - .5f;
							const float r2 = (dx * dx * ratio * ratio + dy * dy) / (radius * radius);
							const float k = (1 - strength) / (1 - strength * r2);
							const auto index = 4 * (y * width + x);
							Expect(frame[index], .5f + dx * k, .0006f, "Camera horizontal scale");
							Expect(frame[index + 1], .5f + dy * k, .0006f, "Camera vertical scale");
						}
					const D3D11_VIEWPORT crop{ 3, 5, float(width - 9), float(height - 13), 0, 1 };
					const Pixel blank{};
					ctx->ClearRenderTargetView(dst.rtv.Get(), blank.data());
					ctx->RSSetViewports(1, &crop);
					ctx->PSSetShaderResources(0, 1, ramp.srv.GetAddressOf());
					ctx->OMSetRenderTargets(1, dst.rtv.GetAddressOf(), nullptr);
					ctx->Draw(3, 0);
					ctx->OMSetRenderTargets(0, nullptr, nullptr);
					ID3D11ShaderResourceView* empty{};
					ctx->PSSetShaderResources(0, 1, &empty);
					const auto subset = Read(dst, "Camera crop");
					for (UINT y = 0; y < height; ++y)
						for (UINT x = 0; x < width; ++x)
							for (UINT c = 0; c < 4; ++c) {
								const auto index = 4 * (y * width + x) + c;
								const bool inside = x >= 3 && x < width - 6 && y >= 5 && y < height - 8;
								Expect(subset[index], inside ? frame[index] : 0.f, 0, "Camera viewport");
							}
				}
			}
		}

		void Motion()
		{
			const auto chart = [](UINT x, UINT y) {
				return Pixel{ float(x < w / 2), float(y >= h / 2), float(x >= w / 2), 1 };
			};
			const auto scene = Source(chart);
			const auto strips = Target(20, h), tiles = Target(20, 20), neighbors = Target(20, 20), output = Target();
			constexpr Pixel velocity{ 300, 1, 1, 0 };
			struct Blur
			{
				Pixel params;
				int count, pad[3];
			};
			ID3D11SamplerState* samplers[]{ linear.Get(), point.Get() };
			ctx->CSSetSamplers(0, 2, samplers);
			auto run = [&](float dx, float dy, bool split, float depthStep, bool reduced = false) {
				Pixel params = velocity;
				if (reduced)
					params = { 300, 40.f / w, 30.f / h, 0 };
				const auto vectors = Source([&](UINT x, UINT y) {
					if (reduced && (x >= 40 || y >= 30))
						return Pixel{ 0, 1, 0, 0 };
					return (split && x >= w / 2) ? Pixel{} : Pixel{ dx / 300, dy / 300, 0, 0 };
				},
					reduced ? 56 : w, reduced ? 40 : h);
				const auto depth = Source([&](UINT x, UINT) {
					return .5f + (x < w / 2 ? -.5f : .5f) * depthStep;
				});
				Commands().Constants(0, std::array<Pixel, 2>{ params, screen });
				const auto verify = [&](const Samples& values) {
					if (split)
						return;
					const float length = std::hypot(dx, dy);
					const float scale = length > 0 ? .5f / length : 0;
					const Pixel encoded{ .5f + dx * scale, .5f + dy * scale, std::min(length / 20, 1.f), 1 };
					for (size_t i = 0; i < values.size(); ++i)
						Expect(values[i], encoded[i % 4], .0005f, "Motion tile");
				};
				verify(Run("MotionBlur/motionblur_horizontalpass.cs.hlsl", { { 0, &vectors } }, { { 0, &strips } }));
				verify(Run("MotionBlur/motionblur_verticalpass.cs.hlsl", { { 0, &strips } }, { { 0, &tiles } }));
				verify(Run("MotionBlur/motionblur_neighborpass.cs.hlsl", { { 0, &tiles } }, { { 0, &neighbors } }));
				Commands().Constants(0, Blur{ params, 16 });
				return Run("MotionBlur/motionblur_blurpass.cs.hlsl",
					{ { 0, &scene }, { 1, &vectors }, { 2, &neighbors }, { 3, &depth } }, { { 0, &output } });
			};
			const auto still = run(0, 0, false, 0);
			for (UINT y = 0; y < h; ++y)
				for (UINT x = 0; x < w; ++x)
					for (UINT c = 0; c < 4; ++c)
						Expect(still[(y * w + x) * 4 + c], chart(x, y)[c], 0, "Motion identity");

			// At (38,28) the checkerboard adds .25 to the first .625-pixel offset.
			// Seven full samples and .875 of the eighth cross the step on either axis.
			constexpr auto p = ((h / 2 - 1) * w + w / 2 - 1) * 4;
			constexpr float amount = 7.875f / 16;
			const auto horizontal = run(10, 0, false, 0);
			const auto vertical = run(0, -10, false, 0);
			Expect(horizontal[p + 2], amount, .0005f, "Motion X");
			Expect(horizontal[p + 1], 0, 0, "Motion X orthogonal");
			Expect(vertical[p + 1], amount, .0005f, "Motion Y");
			Expect(vertical[p + 2], 0, 0, "Motion Y orthogonal");
			// The shader can also read a smaller active region in a padded velocity field.
			// The current FO4 host requires matching sizes after upscaling.
			if (run(10, 0, false, 0, true) != horizontal)
				throw std::runtime_error("Motion read outside the active region");
			run(36, -48, false, 0);
			const auto diagonal = Source([](UINT x, UINT y) {
				return x == 9 && y == 9 ? Pixel{ .8f, .9f, .5f, 1 } : Pixel{ .5f, .5f, 0, 1 };
			},
				20, 20);
			const auto spread = Run("MotionBlur/motionblur_neighborpass.cs.hlsl", { { 0, &diagonal } }, { { 0, &neighbors } });
			const auto magnitude = [&](UINT x, UINT y) { return spread[(y * 20 + x) * 4 + 2]; };
			Expect(magnitude(10, 10), .5f, .0005f, "Motion approaching diagonal");
			Expect(magnitude(8, 8), 0, 0, "Motion departing diagonal");
			Expect(magnitude(9, 8), .5f, .0005f, "Motion axial neighbour");
			Expect(magnitude(11, 11), 0, 0, "Motion outside neighbourhood");
			// Across a moving to stationary edge only the centre spread contributes.
			for (float step : { -1.f, 0.f, 1.f })
				Expect(run(10, 0, true, step)[p + 2], amount * (.5f + .5f * step), .0005f, "Motion depth");
		}

		ComPtr<ID3D11ShaderResourceView> Aperture() const
		{
			// Unit circle, 8 samples per ring index. Both adaptive kernels use this table.
			std::array<Pixel, 120> samples{};
			size_t i = 0;
			for (int ring = 1; ring <= 5; ++ring) {
				const float radius = float(ring) / 5.5f;
				for (int n = 0; n < ring * 8; ++n) {
					const float angle = (float(n) + .5f * (ring % 2)) * 2 * std::numbers::pi_v<float> / float(8 * ring);
					samples[i++] = { radius * std::cos(angle), radius * std::sin(angle), float(ring - 1) / 5, radius };
				}
			}
			D3D11_BUFFER_DESC data{ sizeof(samples), D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0,
				D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Pixel) };
			D3D11_SUBRESOURCE_DATA initial{ samples.data() };
			ComPtr<ID3D11Buffer> buffer;
			Verify(device->CreateBuffer(&data, &initial, &buffer));
			ComPtr<ID3D11ShaderResourceView> result;
			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
			desc.Buffer.NumElements = UINT(samples.size());
			Verify(device->CreateShaderResourceView(buffer.Get(), &desc, &result));
			return result;
		}

		void Depth()
		{
			using cs::features::post_processing::DoFHalfSize;
			constexpr UINT hw = DoFHalfSize(w), hh = DoFHalfSize(h), tw = (hw + 7) / 8, th = (hh + 7) / 8;
			static_assert(DoFHalfSize(1) == 1 && DoFHalfSize(2) == 1 && DoFHalfSize(3) == 2);
			static_assert(DoFHalfSize(2560) == 1280 && DoFHalfSize(1440) == 720);
			constexpr float nearLimit = .10f, farLimit = .06f;
			struct DoF
			{
				Pixel focus, lens, quality;
				float smoothing;
				UINT shape;
				float rotation, petzval;
				UINT autoFocus;
				float nearCap, farCap;
				UINT dilation, tileWidth, tileHeight, halfWidth, halfHeight, mode;
				float scale, radius, reach;
				UINT blades;
				float roundness, area, sensor;
			};
			static_assert(sizeof(DoF) == 128);
			DoF constants{ {}, { 160, 1, 1, 1 }, { 4, 1, .25f, 0 },
				.5f, 0, .125f, .25f, 0, nearLimit, farLimit, 2, tw, th, hw, hh,
				0, 1, 1, nearLimit * w, 8, 1, 1, 36 };
			Commands().Constants(1, constants);
			ctx->CSSetSamplers(0, 1, mirror.GetAddressOf());
			const auto metres = [](UINT x) {
				return x < 13 ? 1.f : x < 24 ? 3.f :
				                  x < 49     ? 4.f :
				                  x < 61     ? 6.f :
				                               19.f;
			};
			const auto depth = Source([&](UINT x, UINT) {
				return (1400.f - 98000.f * .01428f / metres(x)) / 1330.f;
			});
			const auto focus = Source([](UINT, UINT) { return .004f; }, 1, 1);
			const auto chart = [](UINT x, UINT y) {
				return Pixel{ float((x + y) % 2), .25f, float((x / 3 + y / 4) % 2) * 2, 1 };
			};
			const auto scene = Source(chart);
			const auto full = Target(w, h, 1), half = Target(hw, hh, 1), pre = Target(hw, hh);
			const auto coc = Run("CS_CalculateCoC", { { 0, &scene }, { 1, &focus }, { 2, &depth } }, { { 2, &full } });
			for (UINT y = 0; y < h; ++y) {
				for (UINT x = 0; x < w; ++x) {
					// Thin lens in mm, signed radius divided by the 36 mm sensor width.
					const float expected = 160.f * 160 / ((4000 - 160) * 72) * (1 - 4 / metres(x));
					Expect(coc[y * w + x], std::clamp(expected, -nearLimit, farLimit), .000062f, "DoF signed radius");
				}
			}
			const auto tile = Target(tw, th), temp = Target(tw, th), dilated = Target(tw, th);
			const auto bounds = Run("CS_CoCTileFlatten", { { 3, &full } }, { { 3, &tile } });
			for (UINT y = 0; y < th; ++y) {
				for (UINT x = 0; x < tw; ++x) {
					const auto i = (y * tw + x) * 4;
					Expect(bounds[i], coc[16 * x], 0, "DoF tile minimum");
					Expect(bounds[i + 1], coc[std::min(16 * x + 15, w - 1)], 0, "DoF tile maximum");
				}
			}
			Run("CS_CoCTileDilateH", { { 10, &tile } }, { { 3, &temp } });
			const auto spread = Run("CS_CoCTileDilateV", { { 10, &temp } }, { { 3, &dilated } });
			Expect(spread[2], -coc[0] * w, .004f, "DoF near reach");
			Expect(spread[10], 0, 0, "DoF reach outside foreground");

			const auto samples = Aperture();
			const auto farLayer = Target(hw, hh), nearLayer = Target(hw, hh), filtered = Target(hw, hh);
			const auto combined = Target(), smoothed = Target(), output = Target();
			const auto levels = [&](UINT channels) {
				const auto mip = [&](UINT d) { return Target((hw + d - 1) / d, (hh + d - 1) / d, channels); };
				return std::array{ mip(2), mip(4), mip(8) };
			};
			const auto colors = levels(4), circles = levels(1);
			const auto mask = Source([](UINT x, UINT y) {
				return Pixel{ 1, .5f, .125f, float(x < 8 || y >= 8) };
			},
				16, 16);
			struct Case
			{
				const char* rings;
				UINT edge;
				bool custom;
			};
			Samples procedural, masked;
			for (auto [rings, edge, custom] : { Case{}, Case{ "4" }, Case{ "5" }, Case{ "5", 12 }, Case{ "5", 12, true }, Case{ "5", 13, true }, Case{ "5", 12, true } }) {
				const auto bright = Source([&](UINT x, UINT y) {
					const bool band = y > h / 2 - 2 && y < h / 2 + 2;
					return Pixel{ band && x == edge ? 128.f : 0.f, y == h - 1 && x > w - 10 ? 32.f : 0.f,
						band && x == w - 1 ? 64.f : 0.f, 1 };
				});
				const auto& sourceImage = edge ? bright : scene;
				constants.mode = custom;
				Commands().Constants(1, constants);
				Run(rings ? "CS_Downsample" : "CS_DownsampleLegacy", { { 0, &sourceImage }, { 3, &full } }, { { 0, &pre }, { 2, &half } });
				const auto& reduced = images[images.size() - 2].values;
				Expect(reduced[6], rings ? coc[12] : (coc[12] + coc[13]) / 2, .000062f, "DoF edge radius");
				for (bool foreground : { false, true }) {
					const auto* source = foreground ? &farLayer : &pre;
					const auto* target = foreground ? &nearLayer : &farLayer;
					if (rings) {
						for (size_t i = 0; i < colors.size(); ++i) {
							const auto* input = i ? &colors[i - 1] : source;
							if (foreground)
								Run("CS_ReduceColor", { { 0, input } }, { { 0, &colors[i] } });
							else
								Run("CS_ReduceColorCoC", { { 0, input }, { 18, i ? &circles[i - 1] : &half } },
									{ { 0, &colors[i] }, { 2, &circles[i] } });
						}
					}
					const auto name = foreground ? (rings ? "CS_NearGather" : "CS_NearBlur") : (rings ? "CS_FarGather" : "CS_FarBlur");
					Run(name, { { 0, source }, { 8, custom ? &mask : nullptr }, { 9, &half }, { foreground ? 11u : 10u, foreground ? &dilated : &tile }, { 12, &colors[0] }, { 13, &colors[1] }, { 14, &colors[2] }, { 15, &circles[0] }, { 16, &circles[1] }, { 17, &circles[2] } }, { { 0, target } }, rings, samples.Get());
				}
				Run("CS_GatherPostfilter", { { 0, &farLayer }, { 6, &nearLayer } }, { { 0, &filtered }, { 3, &pre } });
				Run("CS_Combiner", { { 0, &sourceImage }, { 3, &full }, { 5, &filtered }, { 6, &pre } }, { { 0, &combined } });
				Run("CS_PostSmoothing1", { { 0, &combined }, { 3, &full } }, { { 0, &smoothed } });
				const auto result = Run("CS_PostSmoothing2AndFocusing",
					{ { 0, &combined }, { 3, &full }, { 7, &smoothed } }, { { 0, &output } });
				if (edge) {
					double nearLight = 0, farLight = 0, bottomLight = 0;
					for (UINT y = 0; y < h; ++y) {
						for (UINT x = 0; x < w; ++x) {
							const auto pos = (y * w + x) * 4;
							if (x > 30)
								Expect(result[pos], 0, 0, "DoF foreground leak");
							if (x < w - 20)
								Expect(result[pos + 2], 0, 0, "DoF background leak");
							if (x != edge)
								nearLight += result[pos];
							if (x != w - 1)
								farLight += result[pos + 2];
							if (y != h - 1)
								bottomLight += result[pos + 1];
						}
					}
					if (!(nearLight > 0 && farLight > 0 && bottomLight > 0))
						throw std::runtime_error("DoF clipped highlight did not spread");
					if (edge == 12) {
						if (!custom)
							procedural = result;
						else {
							if (procedural == result || (!masked.empty() && result != masked))
								throw std::runtime_error("DoF aperture mask or moving edge");
							masked = result;
						}
					}
					continue;
				}
				for (UINT y = 0; y < h; ++y) {
					for (UINT c = 0; c < 4; ++c)
						Expect(result[(y * w + w / 2) * 4 + c], chart(w / 2, y)[c], 0, "DoF focal plane");
					for (UINT x : { 5u, w - 5 })
						Expect(result[(y * w + x) * 4], .5f, .08f, "DoF checkerboard");
				}
			}
		}
	};

	Path Reference()
	{
		constexpr auto key = L"FO4CS_SKYRIM_SHADER_ROOT";
		const auto size = GetEnvironmentVariableW(key, nullptr, 0);
		if (!size)
			return {};
		std::wstring path(size, L'\0');
		if (GetEnvironmentVariableW(key, path.data(), size) != size - 1)
			throw std::runtime_error("Cannot read FO4CS_SKYRIM_SHADER_ROOT");
		path.resize(size - 1);
		return path;
	}
}

void CheckBorders(const std::filesystem::path& root);

void CheckCamera(const std::filesystem::path& root)
{
	CheckBorders(root);
	const auto reference = Reference();
	CameraTest actual(root);
	CameraTest::Frame(actual.Commands());
	auto verify = [&](const char* label, void (CameraTest::*run)()) {
		actual.images.clear();
		(actual.*run)();
		std::printf("Camera WARP %s analytical checks passed\n", label);
		if (reference.empty())
			return;
		if (std::filesystem::equivalent(root, reference))
			throw std::runtime_error("Camera reference must be a separate Skyrim shader tree");
		CameraTest original(reference);
		CameraTest::Frame(original.Commands());
		(original.*run)();
		if (actual.images.size() != original.images.size())
			throw std::runtime_error("Camera capture count differs");
		size_t total = 0;
		for (size_t i = 0; i < actual.images.size(); ++i) {
			const auto& candidate = actual.images[i];
			const auto& expected = original.images[i];
			if (candidate.label != expected.label || candidate.values.size() != expected.values.size())
				throw std::runtime_error("Camera image layout differs");
			for (size_t c = 0; c < expected.values.size(); ++c) {
				if (candidate.values[c] != expected.values[c])
					throw std::runtime_error(candidate.label + " differs from Skyrim at image " + std::to_string(i) +
											 " channel " + std::to_string(c) + " got " + std::to_string(candidate.values[c]) +
											 ", expected " + std::to_string(expected.values[c]));
			}
			total += candidate.values.size();
		}
		std::printf("Camera WARP %s Skyrim comparison passed for %zu images, %zu equal FP16 channels\n", label, actual.images.size(), total);
	};
	verify("lens", &CameraTest::Lens);
	verify("aspect and crop", &CameraTest::Aspect);
	verify("motion", &CameraTest::Motion);
	verify("DoF", &CameraTest::Depth);
}
