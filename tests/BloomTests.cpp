#include "Bloom.h"
#include "CompositeTarget.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderPass.h"

#include <cmath>
#include <cstdio>
#include <limits>

void CheckBloom(ID3D11Device* device, ID3D11DeviceContext* ctx, const std::filesystem::path& root, const std::filesystem::path& upstream)
{
	using namespace cs::shader_test;
	using Pixel = std::array<float, 4>;
	using namespace cs::features::post_processing;
	static_assert(BloomLevels(1, {}) == 1);
	static_assert(BloomLevels(2, {}) == 2);
	static_assert(BloomLevels(2, { .37f }) == 2);
	static_assert(BloomLevels(9, {}) == 1);
	static_assert(BloomLevels(9, { 1 }) == 2);
	static_assert(BloomLevels(9, { .37f }) == 3);
	static_assert(BloomLevels(3, { 1, .37f }) == 3);
	static_assert(BloomLevels(9, { 1, 1, .9f, .75f, .5f, .25f }) == 8);
	static_assert(BloomLevels(9, { 1, 1, 1, 1, 1, 1, 1 }) == 8);
	static_assert(BloomLevels(9, { 0, 0, 0, 0, 0, 0, 0, .37f }) == 9);
	constexpr UINT rtv = D3D11_BIND_RENDER_TARGET;
	constexpr auto raw = DXGI_FORMAT_R32G32B32A32_FLOAT;
	ctx->ClearState();
	Passes test{ device, ctx };
	test.Triangle(root);
	ComPtr<ID3D11SamplerState> border;
	Verify(device->CreateSamplerState(&kBloomSampler, &border));
	ctx->PSSetSamplers(cs::render::kBloomSamplerSlot.first, 1, border.GetAddressOf());
	auto finalPass = test.Pixel(root, std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "Bloom.hlsl");
	auto composite = [&](ID3D11ShaderResourceView* mip, Surface& output) {
		ctx->PSSetShaderResources(cs::render::kPostInputsSlot.first, 1, &mip);
		test.Draw(finalPass.Get(), output, nullptr);
		ID3D11ShaderResourceView* none{};
		ctx->PSSetShaderResources(cs::render::kPostInputsSlot.first, 1, &none);
	};
	// Constant input. At the first pixel, border sampling produces (1/4 * 1/4 + 1/2 * 3/4 + 1/4)^2.
	constexpr Pixel white{ 1, 1, 1, 1 };
	Surface uniform(device, 8, 8, raw, rtv), image(device, 16, 16, raw, rtv);
	ctx->ClearRenderTargetView(uniform.rtv.Get(), white.data());
	test.Constants(3, std::array<Pixel, 3>{ { {}, {}, { 1, 1, 0, 0 } } });
	composite(uniform.srv.Get(), image);
	const auto values = image.Read<Pixel>(ctx);
	if (values[8 * 16 + 8][0] != 1 || values[0][0] != .6875f * .6875f)
		throw std::runtime_error("Bloom sampled outside the image without the zero border");
	// A single invalid radiance must not spread over the whole pyramid. Compare
	// each channel with a clean source, including its two valid neighbours.
	constexpr auto file = "PostProcessing/CODBloom/bloom.ps.hlsl";
	auto threshold = test.Pixel(root, "FO4/PostProcessing/BloomThreshold.ps.hlsl");
	const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
	const std::array<Pixel, 8> chart{ {
		{ inf, 4, 2, 1 }, { 0, 4, 2, 1 }, { 2, nan, 4, 1 }, { 2, 0, 4, 1 },
		{ 4, 2, -inf, 1 }, { 4, 2, 0, 1 }, { -1, -2, -3, 1 }, { 65504, 4, 0, 1 }
	} };
	const D3D11_SUBRESOURCE_DATA initial{ chart.data(), UINT(sizeof(chart)) };
	const Surface invalid(device, 8, 1, raw, 0, &initial), filtered(device, 8, 1, raw, rtv);
	test.Constants(cs::render::kSharedDataSlot, cs::render::SharedDataCB{});
	test.Constants(1, Pixel{ .125f, 1, 1, 1 });
	test.Draw(threshold.Get(), filtered, invalid.srv.Get());
	const auto clean = filtered.Read<Pixel>(ctx);
	for (int i = 0; i < 6; i += 2)
		if (clean[i] != clean[i + 1]) {
			std::fprintf(stderr, "Threshold pixel %d: %.7g %.7g %.7g vs %.7g %.7g %.7g\n", i, clean[i][0], clean[i][1],
				clean[i][2], clean[i + 1][0], clean[i + 1][1], clean[i + 1][2]);
			throw std::runtime_error("Invalid scene channel contaminated bloom");
		}
	if (clean[6] != Pixel{ 0, 0, 0, 1 } || !std::isfinite(clean[7][0]) || clean[7][0] < 65000)
		throw std::runtime_error("Bloom lost a finite HDR highlight or admitted negative light");
	if (upstream.empty()) {
		ctx->ClearState();
		return;
	}

	D3D11_SAMPLER_DESC desc{ D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_BORDER, D3D11_TEXTURE_ADDRESS_BORDER, D3D11_TEXTURE_ADDRESS_BORDER };
	desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
	desc.MaxAnisotropy = 1;
	desc.MaxLOD = D3D11_FLOAT32_MAX;
	ComPtr<ID3D11SamplerState> original;
	Verify(device->CreateSamplerState(&desc, &original));
	ctx->PSSetSamplers(0, 1, original.GetAddressOf());
	ctx->PSSetSamplers(1, 1, original.GetAddressOf());
	D3D11_BLEND_DESC blend{};
	auto& dest = blend.RenderTarget[0];
	dest.BlendEnable = TRUE;
	dest.SrcBlend = D3D11_BLEND_ONE;
	dest.DestBlend = D3D11_BLEND_BLEND_FACTOR;
	dest.BlendOp = D3D11_BLEND_OP_ADD;
	dest.SrcBlendAlpha = D3D11_BLEND_ONE;
	dest.DestBlendAlpha = D3D11_BLEND_ZERO;
	dest.BlendOpAlpha = D3D11_BLEND_OP_ADD;
	dest.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	ComPtr<ID3D11BlendState> accumulate;
	Verify(device->CreateBlendState(&blend, &accumulate));

	Defines ll{ { "ENABLE_LL", "1" } }, first{ { "ENABLE_LL", "1" }, { "FIRST_MIP", "1" } };
	BloomPass bloom;
	Verify(bloom.CreateBlend(device));
	// Reject a resource description without exhausting video memory. The draw
	// must fall back for that size, then recover on the next size change.
	Verify(bloom.Resize(device, 13, 7, 3, DXGI_FORMAT_R16G16B16A16_FLOAT));
	auto* previous = bloom.levels[1].view.get();
	if (SUCCEEDED(bloom.Resize(device, 23, 17, 4, DXGI_FORMAT_UNKNOWN)) ||
		!bloom.blocked || bloom.levels[1].view.get() != previous)
		throw std::runtime_error("Failed bloom resize damaged the previous target or allowed another attempt");
	bloom.ReleaseTargets();
	if (bloom.blocked || bloom.levels[1].view || bloom.levels[0].target)
		throw std::runtime_error("Bloom retained a disabled or rejected pyramid");
	Verify(bloom.Resize(device, 13, 7, 3, DXGI_FORMAT_R16G16B16A16_FLOAT));
	if (bloom.blocked || !bloom.levels[1].view)
		throw std::runtime_error("Bloom could not recover after resizing");
	std::puts("Bloom finite threshold, rejected allocation, release and recovery passed");
	bloom.threshold.copy_from(threshold.Get());
	bloom.first.copy_from(test.Pixel(root, file, "PS_Downsample", { { "FIRST_MIP", "1" } }).Get());
	bloom.down.copy_from(test.Pixel(root, file, "PS_Downsample").Get());
	bloom.up.copy_from(test.Pixel(root, file, "PS_Upsample").Get());
	auto refThreshold = test.Pixel(upstream, file, "PS_Threshold", ll);
	auto refInitial = test.Pixel(upstream, file, "PS_Downsample", first);
	auto refDown = test.Pixel(upstream, file, "PS_Downsample", ll);
	auto refUp = test.Pixel(upstream, file, "PS_Upsample", ll);
	auto refFinal = test.Pixel(upstream, "PostProcessing/Composite/composite.ps.hlsl", "PSComposite", { { "HAS_BLOOM", "1" }, { "ENABLE_LL", "1" } });
	struct Frame
	{
		cs::render::SharedDataCB data{};
		Pixel loadedArea{};
	} frame;
	test.Constants(cs::render::kSharedDataSlot, frame);
	for (auto format : { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT }) {
		UINT support{};
		constexpr UINT required = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE | D3D11_FORMAT_SUPPORT_MIP;
		if (FAILED(device->CheckFormatSupport(format, &support)) || (support & required) != required) {
			if (format == DXGI_FORMAT_R11G11B10_FLOAT)
				continue;
			throw std::runtime_error("Bloom test requires FP16 blending");
		}
		double total = 0, energy = 0;
		float peak = 0;
		size_t count = 0, changed = 0;
		struct Size
		{
			UINT width, height;
			int levels;
		};
		for (auto [w, h, levels] : { Size{ 128, 64, 7 }, Size{ 93, 51, 5 }, Size{ 257, 3, 9 }, Size{ 8, 8, 4 }, Size{ 3, 2, 2 } }) {
			Surface target(device, w, h, raw, rtv), reference(device, w, h, raw, rtv);
			std::vector<Surface> raster;
			Verify(bloom.Resize(device, w, h, levels, format));
			for (int i = 0; i < levels; ++i) {
				const auto& level = bloom.levels[i];
				D3D11_SHADER_RESOURCE_VIEW_DESC view{};
				level.view->GetDesc(&view);
				auto* output = level.target.get();
				ctx->OMSetRenderTargets(1, &output, nullptr);
				const auto extent = CompositeTarget(ctx);
				ctx->OMSetRenderTargets(0, nullptr, nullptr);
				if (extent != (UINT(level.viewport.Width) | (UINT(level.viewport.Height) << 16)))
					throw std::runtime_error("Flare used the base texture size for a smaller target mip");
				if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip != UINT(i) ||
					view.Texture2D.MipLevels != 1 || level.viewport.Width != float(std::max(1u, w >> i)) ||
					level.viewport.Height != float(std::max(1u, h >> i)))
					throw std::runtime_error("Bloom preview has the wrong extent or mip range");
			}
			if (levels < 9 && bloom.levels[levels].view)
				throw std::runtime_error("Resize retained an old bloom level");
			for (int i = 0; i < levels; i++) {
				const UINT width = std::max(1u, w >> i), height = std::max(1u, h >> i);
				raster.emplace_back(device, width, height, format, rtv);
			}
			for (float radius : { 1.0f, 2.25f, 5.0f }) {
				for (int sample = 0; sample < 6; sample++) {
					std::vector<Pixel> data(w * h);
					if (sample == 0)
						data[0] = { 16, 4, 1, 1 };
					else if (sample == 1)
						data[(h / 2) * w + w / 2] = { 2, 8, 32, 1 };
					else {
						for (UINT y = 0; y < h; ++y)
							for (UINT x = 0; x < w; ++x)
								data[y * w + x] = { 4.f * x / w, 1.f * y / h, (x + y) % 3 * .5f, 1 };
					}
					D3D11_SUBRESOURCE_DATA input{ data.data(), w * UINT(sizeof(Pixel)) };
					Surface source(device, w, h, raw, 0, &input);
					Pixel weights{ .125f, radius, 1, 1 };
					test.Constants(1, weights);
					test.Draw(refThreshold.Get(), raster[0], source.srv.Get());
					for (int i = 1; i < levels; i++) {
						test.Draw(i == 1 ? refInitial.Get() : refDown.Get(), raster[i], nullptr, raster[i - 1].srv.Get());
					}
					std::array<float, 8> factors{ 1, .5f, 0, 1, .5f };
					factors[levels - 2] = .25f;
					if (sample == 3)
						factors = { .37f };
					if (sample == 4)
						factors = { 1, .37f };
					if (sample == 5)
						factors = { 1 };
					for (int i = levels - 2; i > 0; --i) {
						weights[2] = i == levels - 2 ? factors[i] : 1.f;
						weights[3] = factors[i - 1];
						test.Constants(1, weights);
						Pixel factor{ weights[3], weights[3], weights[3], 0 };
						ctx->OMSetBlendState(accumulate.Get(), factor.data(), UINT_MAX);
						test.Draw(refUp.Get(), raster[i], nullptr, raster[i + 1].srv.Get());
						ctx->OMSetBlendState(nullptr, nullptr, UINT_MAX);
					}
					const UINT used = BloomLevels(levels, factors);
					ComPtr<ID3D11Buffer> common, coarsest;
					test.Constants(1, Pixel{ .125f, radius, 1, 1 });
					ctx->PSGetConstantBuffers(1, 1, &common);
					test.Constants(1, Pixel{ .125f, radius, factors[used - 2], 1 });
					ctx->PSGetConstantBuffers(1, 1, &coarsest);
					ctx->PSSetSamplers(0, 1, border.GetAddressOf());
					Verify(bloom.Draw(ctx, source.srv.Get(), common.Get(), coarsest.Get(), factors, used));
					ctx->OMSetBlendState(nullptr, nullptr, UINT_MAX);
					ctx->PSSetSamplers(0, 1, original.GetAddressOf());
					ComPtr<ID3D11ShaderResourceView> input0, input1;
					ctx->PSGetShaderResources(0, 1, &input0);
					ctx->PSGetShaderResources(1, 1, &input1);
					ComPtr<ID3D11RenderTargetView> output;
					ctx->OMGetRenderTargets(1, &output, nullptr);
					if (input0 || input1 || output)
						throw std::runtime_error("Bloom retained a scene input or render target");
					std::array<Pixel, 3> settings{ { { float(w), float(h), 0, 0 }, {}, { radius, .73f, 0, 0 } } };
					test.Constants(3, settings);
					test.Draw(refFinal.Get(), reference, nullptr, raster[1].srv.Get());
					composite(bloom.levels[1].view.get(), target);
					const auto x = reference.Read<Pixel>(ctx), y = target.Read<Pixel>(ctx);
					for (UINT i = 0; i < w * h; i++) {
						for (int c = 0; c < 3; c++) {
							const float delta = std::abs(x[i][c] - y[i][c]);
							if (!std::isfinite(delta) || x[i][c] < 0 || y[i][c] < 0)
								throw std::runtime_error("Invalid bloom energy");
							peak = std::max(peak, delta);
							total += delta;
							energy += x[i][c];
							changed += delta != 0;
							++count;
						}
					}
				}
			}
		}
		std::printf("Bloom %s vs Skyrim raster, %zu of %zu channels differ, peak %.9f, absolute error / energy %.9f\n",
			format == DXGI_FORMAT_R11G11B10_FLOAT ? "R11G11B10" : "FP16", changed, count, peak, total / energy);
		if (!(energy > 0) || changed != 0)
			throw std::runtime_error("Bloom resolves differ");
	}
	ctx->ClearState();
}
