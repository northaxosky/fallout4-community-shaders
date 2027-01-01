#include "Bloom.h"
#include "GradingData.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderPass.h"

#include <DirectXPackedVector.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <numeric>
#include <utility>

namespace
{
	using namespace cs::shader_test;
	using Pixel = std::array<float, 4>;
	using Pair = std::array<float, 2>;
	using Histogram = std::array<UINT, 256>;
	using Path = std::filesystem::path;
	using cs::features::post_processing::LocalExposureMip;

	static_assert(LocalExposureMip(8, 1) == 0 && LocalExposureMip(9, 2) == 1);
	static_assert(LocalExposureMip(65, 8) == 3 && LocalExposureMip(3, 3) == 1);
	static_assert(LocalExposureMip(129, 65) == 5);

	void Expect(float actual, float expected, float tolerance, const char* name)
	{
		if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance)
			throw std::runtime_error(std::string(name) + " got " + std::to_string(actual) + ", expected " + std::to_string(expected));
	}

	template <class T>
	struct Storage
	{
		ComPtr<ID3D11Buffer> buffer, staging;
		ComPtr<ID3D11UnorderedAccessView> uav;
		ComPtr<ID3D11ShaderResourceView> srv;

		explicit Storage(ID3D11Device* device)
		{
			D3D11_BUFFER_DESC desc{ sizeof(T), D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE,
				0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(float) };
			Verify(device->CreateBuffer(&desc, nullptr, &buffer));
			Verify(device->CreateUnorderedAccessView(buffer.Get(), nullptr, &uav));
			Verify(device->CreateShaderResourceView(buffer.Get(), nullptr, &srv));
			desc = { sizeof(T), D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
			Verify(device->CreateBuffer(&desc, nullptr, &staging));
		}

		T Read(ID3D11DeviceContext* ctx) const
		{
			ctx->CopyResource(staging.Get(), buffer.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Verify(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			T result;
			std::memcpy(&result, mapped.pData, sizeof(result));
			ctx->Unmap(staging.Get(), 0);
			return result;
		}
	};

	struct Meter
	{
		Pixel areaRange{ 1, 1, .0625f, 8 };
		Pixel adaptation{ 1, 1.5f, 0, 0 };
		Pixel target{ 0, .18f, 0, 0 };
		Pixel weight{ 1, 0, 0, 0 };
		Pixel flare{};
	};

	struct Local
	{
		Pixel curve{ 1.25f, .8f, .45f, .7f };
		Pixel detail{ 1.125f, .5f, 0, -.25f };
		Pixel threshold{ 1, 2, .5f, .3f };
		UINT width{}, height{}, blurWidth{}, blurHeight{};
		Pixel limits{ -13, 18, 0, 0 };
	};
	static_assert(sizeof(Local) == 80 && sizeof(Meter) == 80);

	struct Results
	{
		std::vector<Histogram> bins;
		std::vector<float> history;
		std::vector<std::uint16_t> logs;
		std::vector<Pair> grid;
		std::vector<Pixel> composite, purkinje;
		std::vector<std::uint16_t> vignette, fused;
		size_t draws{};
	};

	struct Exposure
	{
		const Passes commands;
		ID3D11Device* device;
		ID3D11DeviceContext* ctx;
		bool skyrim;
		Storage<Histogram> histogram;
		Storage<float> adapted;
		ComPtr<ID3D11ComputeShader> bin, average, setup, down, horizontal, vertical, grid;
		ComPtr<ID3D11PixelShader> manual, automatic, vignettePS, probe, combined;
		ComPtr<ID3D11ComputeShader> vignetteCS;
		ComPtr<ID3D11SamplerState> clamp, mirror, border;
		Results result;

		Exposure(const Passes& test, const Path& root, bool reference) :
			commands(test), device(test.device), ctx(test.context), skyrim(reference), histogram(device), adapted(device)
		{
			ctx->ClearState();
			constexpr auto meter = "PostProcessing/HistogramAutoExposure/histogram.cs.hlsl";
			constexpr auto local = "PostProcessing/LocalExposure/localexposure.cs.hlsl";
			Defines ll{ { "ENABLE_LL", "1" } };
			bin = commands.Compute(root, meter, "CS_Histogram", ll);
			average = commands.Compute(root, meter, "CS_Average", ll);
			setup = commands.Compute(root, local, "CSSetupLogLuminance", ll);
			down = commands.Compute(root, local, "CSDownsampleLogLuminance", ll);
			horizontal = commands.Compute(root, local, "CSBlurHorizontal", ll);
			vertical = commands.Compute(root, local, "CSBlurVertical", ll);
			grid = commands.Compute(root, local, "CSBuildLuminanceGrid", ll);
			commands.Triangle(root);
			if (skyrim) {
				vignettePS = commands.Pixel(root, "PostProcessing/Vignette/vignette.ps.hlsl");
				constexpr auto file = "PostProcessing/Composite/composite.ps.hlsl";
				ll.emplace_back("HAS_GLARE", "1");
				ll.emplace_back("HAS_LOCAL_EXPOSURE", "1");
				manual = commands.Pixel(root, file, "PSComposite", ll);
				ll.emplace_back("HAS_EXPOSURE", "1");
				automatic = commands.Pixel(root, file, "PSComposite", ll);
				ll.emplace_back("HAS_BLOOM", "1");
				ll.emplace_back("HAS_LENS_FLARE", "1");
				combined = commands.Pixel(root, file, "PSComposite", ll);
			} else {
				vignetteCS = commands.Compute(root, "FO4/PostProcessing/Vignette.cs.hlsl");
				const auto file = Path(FO4CS_TEST_SHADER_DIR) / "Exposure.hlsl";
				manual = commands.Pixel(root, file, "PSExposure", ll);
				probe = commands.Pixel(root, file, "PSMeter", ll);
				automatic = manual;
				ll.emplace_back("AE", "1");
				combined = commands.Pixel(root, "FO4/PostProcessing/Tonemap.ps.hlsl", "main", ll);
				commands.Constants(cs::render::kFO4SharedDataSlot, cs::render::FO4SharedDataCB{});
			}
			D3D11_SAMPLER_DESC desc{};
			desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			desc.MaxAnisotropy = 1;
			desc.MaxLOD = D3D11_FLOAT32_MAX;
			desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
			Verify(device->CreateSamplerState(&cs::features::post_processing::kBloomSampler, &border));
			Verify(device->CreateSamplerState(&desc, &clamp));
			desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR;
			Verify(device->CreateSamplerState(&desc, &mirror));
			ID3D11SamplerState* samplers[]{ clamp.Get(), mirror.Get() };
			ctx->CSSetSamplers(0, 2, samplers);
			ctx->PSSetSamplers(0, 1, samplers);
		}

		void Frame(UINT w, UINT h, float storage = 1) const
		{
			struct
			{
				cs::render::SharedDataCB data{};
				Pixel loadedArea{};
			} frame;
			frame.data.BufferDim = { float(w), float(h), 1.f / w, 1.f / h };
			frame.data.PreExposure = storage;
			frame.data.RcpPreExposure = 1.f / storage;
			commands.Constants(cs::render::kSharedDataSlot, frame);
		}

		Surface Source(UINT w, UINT h, const auto& sample) const
		{
			std::vector<Pixel> pixels;
			for (UINT y = 0; y < h; ++y)
				for (UINT x = 0; x < w; ++x)
					pixels.push_back(sample(x, y));
			D3D11_SUBRESOURCE_DATA data{ pixels.data(), w * UINT(sizeof(Pixel)) };
			return { device, w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, &data };
		}

		// Percentile clipping as overlap with the central 80% of the CDF.
		// Read the GPU bins so this calculation does not rely on CPU hash rounding.
		static float Mean(const Histogram& values, float previous)
		{
			const double total = std::accumulate(values.begin(), values.end(), 0.);
			if (!total)
				return previous;
			double cursor = 0, sum = 0;
			for (UINT i = 1; i < 256; ++i) {
				const double end = cursor + values[i];
				const double kept = std::max(0., std::min(.9 * total, end) - std::max(.1 * total, cursor));
				sum += kept * (-13. + 31. * (i - 1) / 254.);
				cursor = end;
			}
			return float(std::exp2(sum / (.8 * total)));
		}

		float Measure(const Surface& scene, bool reset, float dt, float area = 1, float storage = 1)
		{
			Frame(scene.width, scene.height, storage);
			Meter meter;
			meter.areaRange[0] = meter.areaRange[1] = area;
			const float weight = reset ? 1.f : 1.f - std::exp(-dt * 2);
			meter.adaptation[0] = weight;
			commands.Constants(1, meter);
			const float previous = reset ? .18f : result.history.back();
			if (reset) {
				const UINT zero[4]{};
				ctx->ClearUnorderedAccessViewUint(histogram.uav.Get(), zero);
				ctx->UpdateSubresource(adapted.buffer.Get(), 0, nullptr, &previous, 0, 0);
			}
			ID3D11UnorderedAccessView* empty[2]{};
			ID3D11UnorderedAccessView* outputs[]{ histogram.uav.Get(), adapted.uav.Get() };
			ctx->CSSetShaderResources(0, 1, scene.srv.GetAddressOf());
			ctx->CSSetUnorderedAccessViews(0, skyrim ? 2 : 1, outputs, nullptr);
			ctx->CSSetShader(bin.Get(), nullptr, 0);
			ctx->Dispatch((scene.width + 255) / 256, (scene.height + 255) / 256, 1);
			ctx->CSSetUnorderedAccessViews(0, 2, empty, nullptr);
			result.bins.push_back(histogram.Read(ctx));
			ID3D11ShaderResourceView* none{};
			ctx->CSSetShaderResources(0, 1, &none);
			ctx->CSSetUnorderedAccessViews(0, 2, outputs, nullptr);
			ctx->CSSetShader(average.Get(), nullptr, 0);
			ctx->Dispatch(1, 1, 1);
			ctx->CSSetUnorderedAccessViews(0, 2, empty, nullptr);
			if (histogram.Read(ctx) != Histogram{} || result.bins.back()[0])
				throw std::runtime_error("Histogram clear or reserved bin");
			const float expected = std::lerp(previous, Mean(result.bins.back(), previous), weight);
			const float actual = adapted.Read(ctx);
			Expect(actual, expected, 1e-5f * std::max(1.f, expected), "Meter average");
			result.history.push_back(actual);
			return actual;
		}

		void MeterContinuity()
		{
			using cs::features::post_processing::SceneHistory;
			using Step = SceneHistory::MeterStep;
			const auto low = Source(73, 67, [](UINT, UINT) { return Pixel{ .02f, .02f, .02f, 1 }; });
			const auto high = Source(73, 67, [](UINT, UINT) { return Pixel{ .115f, .115f, .115f, 1 }; });
			constexpr float dt = 1.f / 60;
			const auto ramp = [&](bool release) {
				SceneHistory history;
				const SceneHistory::Inputs inputs{ 1, 73u | (67u << 16) };
				std::array<float, 5> levels{};
				for (UINT frame = 0; frame < levels.size(); ++frame) {
					// Releasing focus, lens or glare invalidates the views on consecutive
					// frames. A second cinematic draw can also rebuild them in this frame.
					if (release && frame > 0 && frame < 4)
						history.rendered.reset();
					const auto step = history.Next(frame, true, false, false);
					if (step != (frame ? Step::Advance : Step::Reset))
						throw std::runtime_error("Unexpected meter reset after releasing scene views");
					levels[frame] = Measure(frame ? high : low, step == Step::Reset, dt);
					history.Complete(frame, step, inputs);
					if (!history.Cached(frame, true, false, inputs) || history.Cached(frame, false, false, inputs) ||
						history.Cached(frame, true, true, inputs) ||
						history.Cached(frame, true, false, { 2, inputs.target }) ||
						history.Cached(frame, true, false, { 1, 64u | (48u << 16) }) ||
						history.Cached(frame, true, false, { 1, inputs.target, true }))
						throw std::runtime_error("Incorrect meter view cache");
					if (release) {
						history.rendered.reset();
						if (history.Cached(frame, true, false, inputs) || history.Next(frame, true, false, frame == 0) != Step::Reuse)
							throw std::runtime_error("Repeated draw advanced adaptation");
					}
				}
				if (history.Next(4, true, true, false) != Step::Reset ||
					history.Next(5, true, false, true) != Step::Reset ||
					history.Next(6, true, false, false) != Step::Reset ||
					history.Next(5, false, false, false) != Step::Off)
					throw std::runtime_error("Resize, cut, skipped frame or disabled meter");
				history.Complete(5, Step::Off, inputs);
				if (!history.Cached(5, false, false, inputs) || history.Next(6, true, false, false) != Step::Reset)
					throw std::runtime_error("Re-enabled meter kept an old reading");
				history.Complete(6, Step::Reset, inputs);
				// A second draw can lose PS b5 or its input SRV. A valid third draw
				// must rebuild the views without stepping exposure or time twice.
				history.Invalidate(6, true);
				if (history.Cached(6, true, false, inputs) || history.Next(6, true, false, false) != Step::Reuse)
					throw std::runtime_error("Missing input lost same-frame adaptation");
				if (history.Delta(6, dt) != 0 || history.Delta(7, dt) != dt ||
					history.Delta(7, -1) != 0 || history.Delta(7, std::numeric_limits<float>::quiet_NaN()) != 0)
					throw std::runtime_error("Scene time advanced twice or accepted an invalid delta");
				history.Complete(6, Step::Reuse, inputs);
				history.Invalidate(7, true);
				if (history.Next(7, true, false, false) != Step::Reset)
					throw std::runtime_error("Lost inputs retained a stale reading");
				return levels;
			};
			const auto uninterrupted = ramp(false);
			const auto released = ramp(true);
			std::printf("Meter continuity %.7f -> %.7f -> %.7f, after releasing views %.7f\n",
				uninterrupted.front(), uninterrupted[1], uninterrupted.back(), released.back());
			if (released != uninterrupted || released[1] <= released[0] || released[1] >= released.back())
				throw std::runtime_error("Scene view invalidation altered the adaptation ramp");
		}

		void History()
		{
			const auto uniform = [&](float v, UINT w = 73, UINT h = 67) {
				return Source(w, h, [=](UINT, UINT) { return Pixel{ v, v, v, 1 }; });
			};
			const auto dark = uniform(.25f), bright = uniform(16);
			// The upstream strict box excludes both zero coordinates, including the
			// only jittered cell in a target smaller than the 8 by 8 sample stride.
			for (const auto& tiny : { uniform(4, 1, 1), uniform(4, 7, 5), uniform(4, 33, 1) })
				Expect(Measure(tiny, true, 1), .18f, 0, "Empty reset");
			const float low = Measure(dark, true, 1);
			const auto darkBins = result.bins.back();
			const float high = Measure(bright, true, 1);
			// Two adjacent bins represent each power-of-two grey. Clipping changes the
			// exact centre by at most an eighth of a bin when one shoulder is removed.
			if (std::abs(std::log2(low) + 2) > .016f || std::abs(std::log2(high) - 4) > .016f)
				throw std::runtime_error("Histogram luminance units");
			for (float scale : { .5f, 2.f }) {
				Expect(Measure(uniform(.25f * scale), true, 1, 1, scale), low, 0, "Meter pre-exposure");
				if (result.bins.back() != darkBins)
					throw std::runtime_error("Histogram pre-exposure");
			}
			for (UINT hz : { 30u, 60u, 120u }) {
				Expect(Measure(dark, true, 0), low, 0, "History after cut");
				for (UINT i = 0; i < hz; ++i)
					Measure(bright, false, 1.f / hz);
				const float last = result.history.back();
				Expect(last, high + (low - high) * std::exp(-2.f), .0001f, "One second adaptation");
				Expect(Measure(dark, false, 0), last, 0, "Paused adaptation");
				Expect(Measure(dark, false, .5f, 0), last, 0, "Zero meter area");
				Expect(Measure(uniform(0), false, 1), last, 0, "All black history");
				Expect(Measure(dark, false, .5f), low + (last - low) * std::exp(-1.f), .00002f, "Dark adaptation");
			}
			const auto chart = Source(513, 259, [](UINT x, UINT y) {
				const float level = (x >= 512 || y >= 256) ? 0x1p20f : x < 48 ? 0x1p-15f :
				                                                   x < 256    ? .5f :
				                                                                8.f;
				return Pixel{ level, level, level, 1 };
			});
			Measure(chart, true, 1);
			if (!result.bins.back()[1] || !result.bins.back()[255])
				throw std::runtime_error("Missing histogram underflow or last partial tile");
			Measure(chart, true, 1, .5f);
			if (result.bins.back()[1] || result.bins.back()[255] || result.bins.back() == Histogram{})
				throw std::runtime_error("Central meter crop");
			std::printf("Exposure WARP %s %zu history samples, dark %.8f, bright %.8f\n", skyrim ? "Skyrim" : "FO4", result.history.size(), low, high);
		}

		struct Grid
		{
			ComPtr<ID3D11Texture3D> texture;
			ComPtr<ID3D11ShaderResourceView> view;
			ComPtr<ID3D11UnorderedAccessView> output;
		};

		Grid Moments(const Surface& log, const std::vector<float>& samples)
		{
			const UINT cols = (log.width + 63) / 64, rows = (log.height + 63) / 64;
			D3D11_TEXTURE3D_DESC desc{ cols, rows, 32, 1, DXGI_FORMAT_R32G32_FLOAT,
				D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE };
			Grid data;
			Verify(device->CreateTexture3D(&desc, nullptr, &data.texture));
			Verify(device->CreateShaderResourceView(data.texture.Get(), nullptr, &data.view));
			Verify(device->CreateUnorderedAccessView(data.texture.Get(), nullptr, &data.output));
			ctx->CSSetShaderResources(1, 1, log.srv.GetAddressOf());
			ctx->CSSetUnorderedAccessViews(1, 1, data.output.GetAddressOf(), nullptr);
			ctx->CSSetShader(grid.Get(), nullptr, 0);
			ctx->Dispatch(cols, rows, 1);
			ID3D11UnorderedAccessView* empty{};
			ID3D11ShaderResourceView* none{};
			ctx->CSSetUnorderedAccessViews(1, 1, &empty, nullptr);
			ctx->CSSetShaderResources(1, 1, &none);
			desc.BindFlags = 0;
			desc.Usage = D3D11_USAGE_STAGING;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			ComPtr<ID3D11Texture3D> copy;
			Verify(device->CreateTexture3D(&desc, nullptr, &copy));
			ctx->CopyResource(copy.Get(), data.texture.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			const auto begin = result.grid.size();
			result.grid.resize(begin + cols * rows * 32);
			Verify(ctx->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			for (UINT z = 0; z < 32; ++z)
				for (UINT y = 0; y < rows; ++y)
					std::memcpy(&result.grid[begin + (z * rows + y) * cols],
						static_cast<const char*>(mapped.pData) + z * mapped.DepthPitch + y * mapped.RowPitch, cols * sizeof(Pair));
			ctx->Unmap(copy.Get(), 0);
			for (UINT y = 0; y < rows; ++y) {
				for (UINT x = 0; x < cols; ++x) {
					float sum = 0, weight = 0, expected = 0, count = 0;
					for (UINT z = 0; z < 32; ++z) {
						const auto& pair = result.grid[begin + (z * rows + y) * cols + x];
						sum += pair[0];
						weight += pair[1];
					}
					for (UINT v = y * 64; v < std::min(log.height, y * 64 + 64); ++v)
						for (UINT u = x * 64; u < std::min(log.width, x * 64 + 64); ++u) {
							expected += samples[v * log.width + u] + 13;
							count += 1;
						}
					Expect(weight, count, 0, "Local grid pixel count");
					// Two grid-bin deposits per pixel, each rounded to 1/4096.
					Expect(sum, expected / 31, count / 4096 + .00025f, "Local grid luminance");
				}
			}
			return data;
		}

		std::vector<float> Analyse(ID3D11ComputeShader* shader, const Surface& output, const Surface& input)
		{
			const bool first = shader == setup.Get();
			constexpr Pixel poison{ -8192, -8192, -8192, -8192 };
			ctx->ClearUnorderedAccessViewFloat(output.uav.Get(), poison.data());
			commands.Dispatch(shader, output, 8, first ? input.srv.Get() : nullptr, first ? nullptr : input.srv.Get());
			const auto values = output.Read<std::uint16_t>(ctx);
			result.logs.insert(result.logs.end(), values.begin(), values.end());
			std::vector<float> decoded;
			for (const auto bits : values) {
				const float sample = DirectX::PackedVector::XMConvertHalfToFloat(bits);
				if (!std::isfinite(sample) || sample < -13 || sample > 18)
					throw std::runtime_error("Local log luminance out of range");
				decoded.push_back(sample);
			}
			return decoded;
		}

		void Resolve(const Surface& scene, const Surface& log, const Surface& blur, const Grid& moments, Local params)
		{
			const auto value = adapted.Read(ctx);
			constexpr Pixel light{ .125f, .25f, .5f, 1 };
			const auto glare = Source(scene.width, scene.height, [&](UINT, UINT) { return light; });
			const auto removal = Source(scene.width, scene.height, [&](UINT, UINT) { return Pixel{ -light[0], -light[1], -light[2], 1 }; });
			const Surface dst(device, scene.width, scene.height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
			const auto pixels = scene.Read<Pixel>(ctx);
			const UINT tMeter = skyrim ? 4 : cs::render::kPostInputsSlot.first + 1;
			const UINT tLocal = skyrim ? 5 : cs::render::kLocalExposureSlot.first;
			const UINT tGlare = skyrim ? 3 : cs::render::kPostSceneSlot.first + 3;
			ID3D11ShaderResourceView* none[3]{};
			ID3D11ShaderResourceView* views[]{ log.srv.Get(), moments.view.Get(), blur.srv.Get() };
			ctx->PSSetShaderResources(tMeter, 1, adapted.srv.GetAddressOf());
			ctx->PSSetShaderResources(tLocal, 3, views);
			bool remapped = false;
			for (bool useMeter : { false, true }) {
				Meter meter;
				if (!useMeter)
					meter.target[1] = 0;
				commands.Constants(skyrim ? 1 : cs::render::kPostCompositeSlot.first, meter);
				const float gain = useMeter ?
				                       meter.target[1] * meter.adaptation[1] / std::clamp(value, meter.areaRange[2], meter.areaRange[3]) :
				                       params.curve[0];
				for (float blend : { -1.f, 0.f, .5f, 1.f }) {
					params.curve[1] = blend < 0 ? 0 : .8f;
					params.detail[1] = std::max(0.f, blend);
					commands.Constants(skyrim ? 2 : cs::render::kLocalExposureConstantsSlot.first, params);
					const auto draw = [&](ID3D11ShaderResourceView* lightView, bool scotopic = false) {
						ctx->PSSetShaderResources(tGlare, 1, &lightView);
						commands.Draw(useMeter ? automatic.Get() : manual.Get(), dst, scene.srv.Get());
						const auto image = dst.Read<Pixel>(ctx);
						auto& destination = scotopic ? result.purkinje : result.composite;
						destination.insert(destination.end(), image.begin(), image.end());
						if (!scotopic)
							++result.draws;
						return image;
					};
					const auto baseline = draw(nullptr);
					const auto lit = draw(glare.srv.Get());
					if (!skyrim) {
						ctx->PSSetShaderResources(tGlare, 1, removal.srv.GetAddressOf());
						commands.Draw(useMeter ? automatic.Get() : manual.Get(), dst, scene.srv.Get());
						const auto reduced = dst.Read<Pixel>(ctx);
						for (size_t i = 0; i < pixels.size(); ++i)
							for (UINT c = 0; c < 3; ++c)
								Expect(reduced[i][c], std::max(0.f, baseline[i][c] - light[c] * gain),
									2e-6f * std::max(1.f, std::abs(baseline[i][c])), "Glare removal after local exposure");
					}
					for (size_t i = 0; i < pixels.size(); ++i) {
						for (UINT c = 0; c < 3; ++c) {
							const float raw = pixels[i][c] * gain;
							const float tolerance = 2e-6f * std::max(1.f, std::abs(lit[i][c]));
							if (blend < 0)
								Expect(baseline[i][c], raw, tolerance, "Global exposure");
							else
								remapped |= std::abs(baseline[i][c] - raw) > .001f;
							Expect(lit[i][c] - baseline[i][c], light[c] * gain, tolerance, "Local exposure on glare");
						}
						Expect(lit[i][3], 1, 0, "Composite alpha");
					}
					if (useMeter && blend == .5f) {
						// Centre each pair of thresholds on the measured EV100, then
						// move the interval by two stops to test both clamped ends.
						const float ev = std::log2(value) + 3;
						const auto shift = [&](float offset) {
							meter.adaptation[2] = ev + offset + 1;
							meter.adaptation[3] = ev + offset - 1;
							meter.target[0] = .7f;
							commands.Constants(skyrim ? 1 : cs::render::kPostCompositeSlot.first, meter);
							return draw(glare.srv.Get(), true);
						};
						const auto day = shift(-2), half = shift(0), night = shift(2);
						if (day != lit || night == day)
							throw std::runtime_error("Purkinje endpoints");
						// After the LMS conversion only the rod signal scales with mix.
						for (size_t i = 0; i < lit.size(); ++i)
							for (UINT c = 0; c < 3; ++c)
								Expect(half[i][c], .5f * (day[i][c] + night[i][c]), 3e-6f * std::max(1.f, lit[i][c]), "Purkinje midpoint");
						meter.target[0] = 0;
						commands.Constants(skyrim ? 1 : cs::render::kPostCompositeSlot.first, meter);
					}
				}
			}
			if (!remapped)
				throw std::runtime_error("No local exposure response");
			ctx->PSSetShaderResources(tGlare, 1, none);
			ctx->PSSetShaderResources(tMeter, 1, none);
			ctx->PSSetShaderResources(tLocal, 3, none);
		}

		void Combined(const Surface& scene, const Surface& log, const Surface& blur, const Grid& moments, Local params)
		{
			using namespace cs::features::post_processing;
			const auto w = scene.width, h = scene.height;
			const Surface dst(device, w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
			const auto bloom = Source(w / 2, h / 2, [&](UINT x, UINT y) {
				return Pixel{ x == 0 ? 32.f : .5f, y % 3 == 2 ? 2.f : .25f, 1, 1 };
			});
			const auto flare = Source(w / 2, h / 2, [&](UINT x, UINT y) {
				return Pixel{ .25f, x % 5 == 0 ? 3.f : 0.f, y == 0 ? 4.f : .5f, 1 };
			});
			const auto glare = Source(w, h, [](UINT, UINT) { return Pixel{ .5f, 0, .25f, 1 }; });
			const auto removed = Source(w, h, [](UINT, UINT) { return Pixel{ -65504, -65504, -65504, 1 }; });
			ID3D11ShaderResourceView* local[]{ log.srv.Get(), moments.view.Get(), blur.srv.Get() };
			const UINT tLocal = skyrim ? 5 : cs::render::kLocalExposureSlot.first;
			const UINT tMeter = skyrim ? 4 : cs::render::kPostInputsSlot.first + 1;
			ctx->PSSetShaderResources(tLocal, 3, local);
			ctx->PSSetShaderResources(tMeter, 1, adapted.srv.GetAddressOf());
			ctx->PSSetSamplers(skyrim ? 1 : cs::render::kBloomSamplerSlot.first, 1, border.GetAddressOf());
			commands.Constants(skyrim ? 2 : cs::render::kLocalExposureConstantsSlot.first, params);
			if (!skyrim) {
				const std::array<Pixel, 5> film{ Pixel{}, Pixel{ 1, 1, .18f, .02f }, Pixel{ 1, 0, 1, 1 } };
				commands.Constants(1, ColorCB{});
				commands.Constants(2, film);
				commands.Constants(11, GradeOutput{ {}, 1, { 1, 1, 1 }, -1, {}, 0, 1 });
				auto host = cs::render::FO4SharedDataCB{};
				host.PostOutput = { 1, 1, 1, 0 };
				commands.Constants(cs::render::kFO4SharedDataSlot, host);
				ctx->PSSetSamplers(cs::render::kLensSamplerSlot.first, 1, clamp.GetAddressOf());
				ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first, 1, scene.srv.GetAddressOf());
			}
			const auto before = adapted.Read(ctx);
			const auto draw = [&](unsigned mask, bool negative = false, bool record = true) {
				Meter meter;
				meter.target[2] = 3;
				meter.target[3] = (mask & 1) ? .125f : 0.f;
				meter.flare = { .25f, .75f, 1, mask & 2 ? .5f : 0.f };
				meter.weight[3] = std::bit_cast<float>(w | (h << 16));
				if (mask & 8) {
					meter.adaptation[2] = std::log2(before) + 4;
					meter.adaptation[3] = std::log2(before) + 2;
					meter.target[0] = .5f;
				}
				ID3D11ShaderResourceView* lights[]{ mask & 2 ? flare.srv.Get() : nullptr, nullptr,
					negative ? removed.srv.Get() : mask & 4 ? glare.srv.Get() :
															  nullptr };
				if (skyrim) {
					commands.Constants(1, meter);
					const Pixel size{ float(w), float(h), float(flare.width), float(flare.height) };
					commands.Constants(3, std::array<Pixel, 3>{ size, meter.flare, Pixel{ 3, meter.target[3] } });
					ctx->PSSetShaderResources(2, 1, lights);
					ctx->PSSetShaderResources(3, 1, lights + 2);
				} else {
					commands.Constants(3, meter);
					ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first + 1, 3, lights);
					ctx->PSSetShaderResources(cs::render::kPostInputsSlot.first, 1, bloom.srv.GetAddressOf());
				}
				commands.Draw(combined.Get(), dst, scene.srv.Get(), skyrim ? bloom.srv.Get() : nullptr);
				const auto image = dst.Read<Pixel>(ctx);
				if (!negative && record) {
					result.composite.insert(result.composite.end(), image.begin(), image.end());
					++result.draws;
				}
				return image;
			};
			const auto base = draw(0), soft = draw(1), ghost = draw(2), scatter = draw(4), all = draw(7);
			const auto night = draw(15);
			if (base == soft || base == ghost || base == scatter || night == all || base != draw(0) || adapted.Read(ctx) != before)
				throw std::runtime_error("Composite enablement or exposure history");
			const auto clipped = skyrim ? std::vector<Pixel>{} : draw(3, true);
			for (size_t i = 0; i < base.size(); ++i) {
				for (UINT c = 0; c < 3; ++c) {
					const float extra = (soft[i][c] - base[i][c]) + (ghost[i][c] - base[i][c]);
					const float tolerance = 2e-6f * std::max(1.f, all[i][c]);
					Expect(all[i][c], scatter[i][c] + extra, tolerance, "Combined light order");
					if (!skyrim)
						Expect(clipped[i][c], extra, tolerance, "Glare removed independent highlights");
				}
			}
			if (!skyrim) {
				const auto invalid = Source(w, h, [](UINT, UINT) {
					return Pixel{ std::numeric_limits<float>::infinity(), 2, std::numeric_limits<float>::quiet_NaN(), 1 };
				});
				ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first, 1, invalid.srv.GetAddressOf());
				params.curve[1] = 0;
				commands.Constants(cs::render::kLocalExposureConstantsSlot.first, params);
				const float expected = 2 * .18f * 1.5f / std::clamp(before, .0625f, 8.f);
				for (const auto& p : draw(0, false, false)) {
					Expect(p[0], 0, 0, "Infinite scene sample");
					Expect(p[1], expected, 2e-6f, "Finite scene sample");
					Expect(p[2], 0, 0, "NaN scene sample");
				}
			}
			ID3D11ShaderResourceView* none[4]{};
			ctx->PSSetShaderResources(tLocal, 3, none);
			ctx->PSSetShaderResources(tMeter, 1, none);
			if (skyrim)
				ctx->PSSetShaderResources(2, 2, none);
			else {
				ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first, 4, none);
				ctx->PSSetShaderResources(cs::render::kPostInputsSlot.first, 1, none);
				commands.Constants(cs::render::kFO4SharedDataSlot, cs::render::FO4SharedDataCB{});
			}
		}

		void GameMeter()
		{
			constexpr float nan = std::numeric_limits<float>::quiet_NaN();
			constexpr float inf = std::numeric_limits<float>::infinity();
			struct Probe
			{
				Pixel input;
				bool valid;
			};
			constexpr Probe rows[]{
				{ { .64f, 4, .25f, .75f }, true },
				{ { 2, 2, 2, .5f }, true },
				{ { .25f, 8, 0, .125f }, true },
				{ { .64f, 0, 0, 0 }, false },
				{ { .64f, 1, 2, .5f }, false },
				{ { .64f, 3, -.5f, .5f }, false },
				{ { .64f, 4, 0, 0 }, false },
				{ { .64f, nan, 0, 1 }, false },
				{ { .64f, 4, inf, 1 }, false },
				{ { .64f, 4, 0, nan }, false },
				{ { nan, 4, .25f, .75f }, true },
				{ { inf, 4, .25f, .75f }, true }
			};
			constexpr UINT count = UINT(std::size(rows));
			const auto source = Source(count, 1, [&](UINT x, UINT) { return rows[x].input; });
			const Surface output(device, count, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
			const UINT slot = cs::render::kPostInputsSlot.first + 1;
			Meter meter;
			const auto render = [&]() {
				commands.Constants(cs::render::kPostCompositeSlot.first, meter);
				commands.Draw(probe.Get(), output, source.srv.Get());
				return output.Read<Pixel>(ctx);
			};
			meter.target[1] = 0;
			const auto disabled = render();
			Expect(disabled[0][0], rows[0].input[0], 0, "Disabled meter gain");
			Expect(disabled[0][1], 0, 0, "Disabled meter target");
			meter.target[1] = .18f;
			UINT checked = 1;
			for (float luminance : { .03125f, .5f, 16.f }) {
				ctx->UpdateSubresource(adapted.buffer.Get(), 0, nullptr, &luminance, 0, 0);
				ctx->PSSetShaderResources(slot, 1, adapted.srv.GetAddressOf());
				for (bool imageSpace : { false, true }) {
					for (float amount : { 0.f, .5f, 1.f }) {
						meter.weight = { amount, float(imageSpace), 0, 0 };
						const auto values = render();
						for (UINT i = 0; i < count; ++i) {
							const auto& row = rows[i];
							const auto& [game, upper, lower, key] = row.input;
							const bool useImage = imageSpace && row.valid;
							const float target = useImage ? key : .18f;
							const float measured = useImage ? std::clamp(target / (luminance + .001f), lower, upper) :
							                                  target / std::clamp(luminance, .0625f, 8.f);
							// The midpoint in stops is the geometric mean. Invalid game
							// data must leave the independent meter at full strength.
							float expected = measured;
							if ((!imageSpace || row.valid) && std::isfinite(game)) {
								if (amount == 0)
									expected = game;
								else if (amount == .5f)
									expected = std::sqrt(game * measured);
							}
							Expect(values[i][0], expected * 1.5f, 2e-6f * std::max(1.f, expected), "Game meter gain");
							Expect(values[i][1], target, 0, "Game meter target");
							++checked;
						}
					}
				}
				ID3D11ShaderResourceView* none{};
				ctx->PSSetShaderResources(slot, 1, &none);
			}
			std::printf("Exposure WARP %u FO4 game gain and target checks passed\n", checked);
		}

		void Vignette(UINT w, UINT h)
		{
			using Half = std::array<std::uint16_t, 4>;
			Frame(w, h);
			const auto scene = Source(w, h, [](UINT, UINT) { return Pixel{ 4, .25f, .5f, 1 }; });
			const UINT flags = skyrim ? D3D11_BIND_RENDER_TARGET : D3D11_BIND_UNORDERED_ACCESS;
			const Surface output(device, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, flags);
			const Surface restored(device, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET);
			constexpr std::array<Pixel, 4> cases{ { { 1, 1, 0, 0 }, { 1, 1, 2, 0 }, { .2f, .75f, 4, 0 }, { 1.5f, .25f, 1.5f, 0 } } };
			for (const auto& lens : cases) {
				const float aspect = float(h) / w / lens[1];
				if (skyrim) {
					commands.Constants(1, std::array<Pixel, 2>{ { { lens[0], lens[1], lens[2], aspect }, { 1.f / w, 1.f / h } } });
					commands.Draw(vignettePS.Get(), output, scene.srv.Get());
				} else {
					commands.Constants(1, std::array<Pixel, 2>{ { { lens[0], aspect, lens[2], 0 }, { 1.f / w, 1.f / h } } });
					commands.Dispatch(vignetteCS.Get(), output, 8, scene.srv.Get());
				}
				const auto values = output.Read<Half>(ctx);
				for (UINT y = 0; y < h; ++y)
					for (UINT x = 0; x < w; ++x) {
						const auto& sample = values[y * w + x];
						const float dx = (x + .5f) / w - .5f, dy = ((y + .5f) / h - .5f) * aspect;
						const float expected = 4 * std::pow(1 + (dx * dx + dy * dy) / (lens[0] * lens[0]), -.5f * lens[2]);
						Expect(DirectX::PackedVector::XMConvertHalfToFloat(sample[0]), expected,
							.0011f * std::max(.001f, expected), "Vignette falloff");
						for (UINT c = 0; c < 3; ++c)
							result.vignette.push_back(sample[c]);
					}
				if (!skyrim) {
					cs::render::FO4SharedDataCB host{};
					host.PostVignette = { lens[0], aspect, lens[2], 0 };
					commands.Constants(cs::render::kFO4SharedDataSlot, host);
					Local neutral{};
					neutral.curve = { 1, 0, 0, 0 };
					commands.Constants(cs::render::kLocalExposureConstantsSlot.first, neutral);
					Meter meter{};
					meter.target[1] = 0;
					commands.Constants(cs::render::kPostCompositeSlot.first, meter);
					commands.Draw(manual.Get(), restored, scene.srv.Get());
					const auto fused = restored.Read<Half>(ctx);
					for (const auto& pixel : fused)
						for (UINT c = 0; c < 3; ++c)
							result.fused.push_back(pixel[c]);
					meter.weight[2] = std::bit_cast<float>(1u);  // PostVignetteApplied is uint.
					commands.Constants(cs::render::kPostCompositeSlot.first, meter);
					commands.Draw(manual.Get(), restored, output.srv.Get());
					if (restored.Read<Half>(ctx) != values)
						throw std::runtime_error("Vignette applied twice");
				}
			}
		}

		void Chart(UINT width, UINT height, UINT edge = 0)
		{
			// Upstream rounds up to count levels, then uses the texture's native
			// floor dimensions for the views. Cap odd squares at D3D11's last mip.
			UINT w = width, h = height, last = 0, longest = std::max(w, h);
			while (w > 1 && h > 1 && last < 5 && longest > 1) {
				++last;
				w = (w + 1) / 2;
				h = (h + 1) / 2;
				longest >>= 1;
			}
			const auto mip = LocalExposureMip(width, height);
			if (last != mip)
				throw std::runtime_error("Local exposure pyramid length");
			if (!skyrim)
				last = mip;
			Local params;
			params.width = width;
			params.height = height;
			params.blurWidth = std::max(1u, width >> last);
			params.blurHeight = std::max(1u, height >> last);
			params.detail[2] = std::min(.5f * params.blurWidth, 64.f);
			Frame(width, height);
			commands.Constants(1, params);
			const auto pattern = [&](UINT x, UINT y) {
				if (x == 0 && y == 0)
					return 8.f;
				if (x + 1 == width && y + 1 == height)
					return 0.f;
				return x < width / 2 ? .03125f : y < height / 2 ? 4.f :
				                                                  .5f;
			};
			const auto sample = [&](UINT x, UINT y) {
				if (edge) {
					if (x == edge)
						return Pixel{ .001f, .001f, 32, 1 };
					return x < edge ? Pixel{ 4, .001f, 0, 1 } : Pixel{ 0, 1.f * y / height, .03125f, 1 };
				}
				const auto v = pattern(x, y);
				return Pixel{ v, v, v, 1 };
			};
			const auto scene = Source(width, height, sample);
			std::vector<Surface> chain;
			for (UINT i = 0; i <= last; ++i)
				chain.emplace_back(device, std::max(1u, width >> i), std::max(1u, height >> i), DXGI_FORMAT_R16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			const auto samples = Analyse(setup.Get(), chain.front(), scene);
			std::vector<float> full;
			if (edge) {
				const Surface precise(device, width, height, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
				commands.Dispatch(setup.Get(), precise, 8, scene.srv.Get());
				full = precise.Read<float>(ctx);
			}
			for (UINT y = 0; y < height; ++y)
				for (UINT x = 0; x < width; ++x) {
					const auto p = sample(x, y);
					const float luma = .2125f * p[0] + .7154f * p[1] + .0721f * p[2];
					const float expected = std::log2(std::max(luma, 0x1p-13f));
					const auto index = y * width + x;
					if (edge) {
						// Separate the log calculation from the WARP R16_FLOAT UAV store.
						Expect(full[index], expected, 2e-6f, "Chromatic log luminance");
						const auto bits = std::bit_cast<std::uint32_t>(full[index]);
						Expect(samples[index], std::bit_cast<float>(bits & ~0x1fffu), 0, "Stored log luminance");
					} else {
						Expect(samples[index], expected, .004f, "Local scene units");
					}
				}
			for (UINT i = 1; i <= last; ++i)
				Analyse(down.Get(), chain[i], chain[i - 1]);
			Surface temp(device, params.blurWidth, params.blurHeight, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			Surface blurred(device, params.blurWidth, params.blurHeight, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			Analyse(horizontal.Get(), temp, chain.back());
			const auto broad = Analyse(vertical.Get(), blurred, temp);
			if (width == 1 && height == 1)
				Expect(broad[0], 3, .004f, "Single pixel local blur");
			const auto moments = Moments(chain.front(), samples);
			Measure(scene, true, 0);
			Resolve(scene, chain.front(), blurred, moments, params);
			if (edge == 64)
				Combined(scene, chain.front(), blurred, moments, params);
		}

		void Crop()
		{
			// Pixels outside the active rectangle contain extreme radiance. The
			// first reduction must read only the active source and clip negatives.
			constexpr UINT width = 13, height = 9;
			Frame(width, height);
			Local params;
			params.width = width;
			params.height = height;
			commands.Constants(1, params);
			const auto scene = Source(32, 16, [](UINT x, UINT y) {
				if (x >= width || y >= height)
					return Pixel{ 65504, 65504, 65504, 1 };
				return x & 1 ? Pixel{ -50, .25f, -.5f, 1 } : Pixel{ -1, -1, -1, 1 };
			});
			const Surface log(device, width, height, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			const auto samples = Analyse(setup.Get(), log, scene);
			for (UINT i = 0; i < width * height; ++i)
				Expect(samples[i], (i % width) & 1 ? std::log2(.7154f * .25f) : -13.f, .004f, "Local exposure crop");
			Moments(log, samples);
		}

		Results Run()
		{
			History();
			MeterContinuity();
			Chart(1, 1);
			Chart(3, 3);
			Chart(8, 1);
			Chart(9, 2);
			Chart(65, 8);
			Chart(129, 65);
			Chart(257, 131);
			Crop();
			// Move a saturated feature through a 64-pixel grid boundary and back.
			const auto start = result.composite.size();
			Chart(129, 67, 63);
			const auto end = result.composite.size();
			Chart(129, 67, 64);
			Chart(129, 67, 65);
			Chart(129, 67, 63);
			if (!std::equal(result.composite.begin() + start, result.composite.begin() + end, result.composite.end() - (end - start)))
				throw std::runtime_error("Local exposure kept a previous frame's edge");
			Vignette(93, 51);
			Vignette(211, 17);
			Vignette(17, 211);
			if (!skyrim)
				GameMeter();
			ctx->ClearState();
			std::printf("Exposure WARP %s analytical checks passed for %zu frames, %zu half values, %zu grid pairs, %zu composites\n",
				skyrim ? "Skyrim" : "FO4", result.history.size(), result.logs.size(), result.grid.size(), result.draws);
			return std::move(result);
		}
	};
}

void CheckExposure(const std::filesystem::path& root)
{
	using namespace cs::shader_test;
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> ctx;
	Verify(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &ctx));
	const Passes commands{ device.Get(), ctx.Get() };
	const auto actual = Exposure(commands, root, false).Run();
	constexpr auto key = L"FO4CS_SKYRIM_SHADER_ROOT";
	const auto size = GetEnvironmentVariableW(key, nullptr, 0);
	if (!size)
		return;
	std::wstring path(size, L'\0');
	if (GetEnvironmentVariableW(key, path.data(), size) != size - 1)
		throw std::runtime_error("Cannot read FO4CS_SKYRIM_SHADER_ROOT");
	path.resize(size - 1);
	if (std::filesystem::equivalent(root, path))
		throw std::runtime_error("Exposure reference must be a separate Skyrim shader tree");
	const auto original = Exposure(commands, path, true).Run();
	if (actual.bins != original.bins || actual.history != original.history)
		throw std::runtime_error("Histogram or adaptation history differs from Skyrim");
	if (actual.logs != original.logs || actual.grid != original.grid)
		throw std::runtime_error("Log base or bilateral grid differs from Skyrim");
	if (actual.draws != original.draws || actual.composite.size() != original.composite.size())
		throw std::runtime_error("Composite image count differs from Skyrim");
	double error = 0, energy = 0;
	float peak = 0;
	size_t changed = 0;
	for (size_t i = 0; i < actual.composite.size(); ++i) {
		for (UINT c = 0; c < 3; ++c) {
			const float value = actual.composite[i][c], expected = original.composite[i][c];
			const float difference = std::abs(value - expected);
			// The automatic and manual branches preserve Skyrim's two different
			// multiplication orders. On the same WARP device both must match exactly.
			Expect(value, expected, 0, "Exposure composite");
			peak = std::max(peak, difference);
			changed += difference != 0;
			error += difference;
			energy += std::abs(expected);
		}
	}
	std::printf("Exposure WARP matched %zu bins, %zu history values, %zu log values and %zu grid channels\n",
		actual.bins.size() * 256, actual.history.size(), actual.logs.size(), actual.grid.size() * 2);
	std::printf("Exposure WARP %zu composites vs Skyrim, %zu of %zu RGB channels differ, peak %.9g, absolute error / energy %.9g\n",
		actual.draws, changed, actual.composite.size() * 3, peak, error / energy);

	if (actual.purkinje.size() != original.purkinje.size() || actual.purkinje.empty())
		throw std::runtime_error("Purkinje image count differs");
	peak = 0;
	changed = 0;
	for (size_t i = 0; i < actual.purkinje.size(); ++i)
		for (UINT c = 0; c < 3; ++c) {
			const float value = actual.purkinje[i][c], expected = original.purkinje[i][c];
			Expect(value, expected, 0, "Purkinje comparison");
			peak = std::max(peak, std::abs(value - expected));
			changed += value != expected;
		}
	std::printf("Exposure WARP Purkinje vs Skyrim, %zu of %zu RGB channels differ, peak %.9g\n",
		changed, actual.purkinje.size() * 3, peak);

	const auto vignette = [&](const auto& values, const char* name) {
		if (values.size() != original.vignette.size() || values.empty())
			throw std::runtime_error("Vignette image count differs");
		size_t differing = 0;
		int steps = 0;
		for (size_t i = 0; i < values.size(); ++i) {
			differing += values[i] != original.vignette[i];
			steps = std::max(steps, std::abs(int(values[i]) - int(original.vignette[i])));
		}
		std::printf("Exposure WARP vignette %s vs Skyrim, %zu of %zu RGB channels differ, maximum %d FP16 steps\n",
			name, differing, values.size(), steps);
		if (differing)
			throw std::runtime_error("Vignette differs from Skyrim");
	};
	vignette(actual.vignette, "compute");
	vignette(actual.fused, "fused");
}
