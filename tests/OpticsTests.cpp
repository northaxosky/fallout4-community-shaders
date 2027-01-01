#include "GradingData.h"
#include "LensImaging.h"
#include "PhysicalGlare.h"
#include "PostProcessingValues.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderPass.h"

#include "../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensAperture.h"
#include "../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensBindings.h"
#include "../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensCamera.h"
#include "../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensGhostWave.h"
#include "../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensImagingGPU.h"

#include <DirectXPackedVector.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <type_traits>
#include <utility>

namespace
{
	using namespace cs::shader_test;
	using namespace cs::features::post_processing;
	namespace lens = PhysicalLensImaging;
	namespace glass = PhysicalLensOptics;
	namespace ghostWave = PhysicalLensGhostWave;
	using Path = std::filesystem::path;
	using Pixel = std::array<float, 4>;
	using Record = std::array<float, 8>;
	using Pair = std::array<float, 2>;
	using Half = std::array<std::uint16_t, 4>;
	using Triple = std::array<double, 3>;
	constexpr UINT w = 97, h = 65, hw = (w + 1) / 2, hh = (h + 1) / 2;
	constexpr UINT cols = (hw + 7) / 8, rows = (hh + 7) / 8;
	constexpr auto rgba = DXGI_FORMAT_R32G32B32A32_FLOAT;
	constexpr Pixel emitter{ 96, 72, 48, 1 };

	void Expect(double actual, double expected, double tolerance, const char* label)
	{
		if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance)
			throw std::runtime_error(std::string(label) + " got " + std::to_string(actual) + ", expected " + std::to_string(expected));
	}

	void CheckVignette(const Passes& commands, const Path& root)
	{
		const auto shader = commands.Pixel(root, Path(FO4CS_TEST_SHADER_DIR) / "Optics.hlsl", "PSVignette", { { "VIGNETTE_PROBE", "1" } });
		const Surface result{ commands.device, 1, 1, rgba, D3D11_BIND_RENDER_TARGET };
		commands.Triangle(root);
		cs::render::FO4SharedDataCB host{};
		const auto sample = [&](const char* label, float u, float v, float expected) {
			commands.Constants(cs::render::kFO4SharedDataSlot, host);
			commands.Constants(0, Pixel{ u, v, 0, 0 });
			commands.Draw(shader.Get(), result, nullptr);
			const auto pixel = result.Read<Pixel>(commands.context).front();
			for (const auto value : pixel)
				Expect(value, expected, .001, label);
		};
		sample("Vignette disabled", 0, 0, 1);
		host.PostVignette = { .5f, .5f, 2, 0 };
		sample("Vignette centre", .5f, .5f, 1);
		sample("Vignette left", 0, .5f, .5f);
		sample("Vignette right", 1, .5f, .5f);
		sample("Vignette top", .5f, 0, .8f);
		sample("Vignette bottom", .5f, 1, .8f);
		sample("Vignette corner", 1, 1, 4.f / 9);
		host.PostVignette.x = 0;
		sample("Vignette zero focal length", .5f, .5f, 1);
		sample("Vignette minimum focal length", .5001f, .5f, .5f);
	}

	bool OpticsOption(const wchar_t* key)
	{
		wchar_t option[2]{};
		return GetEnvironmentVariableW(key, option, 2) == 1 && option[0] == L'1';
	}

	struct Bands
	{
		ComPtr<ID3D11Texture2D> texture;
		ComPtr<ID3D11ShaderResourceView> srv;
		ComPtr<ID3D11UnorderedAccessView> uav;
		UINT width, height;

		Bands(ID3D11Device* device, UINT x, UINT y, DXGI_FORMAT format, UINT levels = 1, UINT extra = 0) :
			width(x), height(y)
		{
			D3D11_TEXTURE2D_DESC desc{ width, height, levels, 3, format, { 1, 0 }, D3D11_USAGE_DEFAULT,
				D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | extra };
			Verify(device->CreateTexture2D(&desc, nullptr, &texture));
			Verify(device->CreateShaderResourceView(texture.Get(), nullptr, &srv));
			Verify(device->CreateUnorderedAccessView(texture.Get(), nullptr, &uav));
		}

		template <class T>
		std::vector<T> Read(const Passes& commands, UINT level = 0) const
		{
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			if (sizeof(T) != (desc.Format == rgba ? sizeof(Pixel) : sizeof(float)))
				throw std::runtime_error("Unexpected optics array format");
			Surface slice(commands.device, width >> level, height >> level, desc.Format, 0);
			std::vector<T> result;
			for (UINT i = 0; i < 3; ++i) {
				commands.context->CopySubresourceRegion(slice.texture.Get(), 0, 0, 0, 0,
					texture.Get(), D3D11CalcSubresource(level, i, desc.MipLevels), nullptr);
				const auto layer = slice.Read<T>(commands.context);
				result.insert(result.end(), layer.begin(), layer.end());
			}
			return result;
		}
	};

	struct Storage
	{
		ComPtr<ID3D11Buffer> data;
		ComPtr<ID3D11ShaderResourceView> srv;
		ComPtr<ID3D11UnorderedAccessView> uav;

		enum class Kind
		{
			Structured,
			Raw,
			Dispatch
		};

		template <class T>
		Storage(ID3D11Device* device, const std::vector<T>& input, Kind kind = Kind::Structured)
		{
			const bool raw = kind != Kind::Structured;
			D3D11_BUFFER_DESC desc{ UINT(sizeof(T) * input.size()), D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
			desc.MiscFlags = raw ? D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS : D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			if (kind == Kind::Dispatch) {
				desc.MiscFlags |= D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
				desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
			}
			if (!raw) {
				desc.StructureByteStride = sizeof(T);
				desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
			}
			D3D11_SUBRESOURCE_DATA initial{ input.data() };
			Verify(device->CreateBuffer(&desc, &initial, &data));
			if (raw) {
				D3D11_SHADER_RESOURCE_VIEW_DESC view{};
				view.Format = DXGI_FORMAT_R32_TYPELESS;
				view.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
				view.BufferEx.NumElements = desc.ByteWidth / 4;
				view.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
				Verify(device->CreateShaderResourceView(data.Get(), &view, &srv));
				if (kind == Kind::Dispatch) {
					D3D11_UNORDERED_ACCESS_VIEW_DESC out{};
					out.Format = view.Format;
					out.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
					out.Buffer.NumElements = view.BufferEx.NumElements;
					out.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
					Verify(device->CreateUnorderedAccessView(data.Get(), &out, &uav));
				}
			} else {
				Verify(device->CreateShaderResourceView(data.Get(), nullptr, &srv));
				Verify(device->CreateUnorderedAccessView(data.Get(), nullptr, &uav));
			}
		}

		template <class T>
		std::vector<T> Read(const Passes& commands) const
		{
			D3D11_BUFFER_DESC source{};
			data->GetDesc(&source);
			if (sizeof(T) != (source.StructureByteStride ? source.StructureByteStride : sizeof(UINT)) || source.ByteWidth % sizeof(T))
				throw std::runtime_error("Unexpected optics buffer layout");
			const D3D11_BUFFER_DESC desc{ source.ByteWidth, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
			ComPtr<ID3D11Buffer> staging;
			Verify(commands.device->CreateBuffer(&desc, nullptr, &staging));
			std::vector<T> output(desc.ByteWidth / sizeof(T));
			auto* ctx = commands.context;
			ctx->CopyResource(staging.Get(), data.Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			Verify(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
			std::memcpy(output.data(), mapped.pData, desc.ByteWidth);
			ctx->Unmap(staging.Get(), 0);
			return output;
		}
	};

	struct Snapshot
	{
		std::string name;
		std::vector<float> values;
	};

	// Skyrim uses b4 for diffraction and b5 for beam channels. The FO4
	// compiler reserves those slots, so compile these references with
	// Skyrim's FXC options and verify their bindings before drawing.
	struct SkyrimIncludes final : ID3DInclude
	{
		Path root;
		std::vector<ComPtr<ID3DBlob>> files;

		HRESULT STDMETHODCALLTYPE Open(D3D_INCLUDE_TYPE, LPCSTR name, LPCVOID, LPCVOID* data, UINT* bytes) override
		{
			try {
				ComPtr<ID3DBlob> file;
				const auto path = root / name;
				const HRESULT result = D3DReadFileToBlob(path.c_str(), &file);
				if (FAILED(result))
					return result;
				files.push_back(file);
				*data = file->GetBufferPointer();
				*bytes = UINT(file->GetBufferSize());
				return S_OK;
			} catch (...) {
				return E_FAIL;
			}
		}

		HRESULT STDMETHODCALLTYPE Close(LPCVOID) override { return S_OK; }
	};

	ComPtr<ID3DBlob> SkyrimCode(const Path& root, const Path& file, const char* entry, bool vertex, const Defines& options)
	{
		SkyrimIncludes includes;
		includes.root = root;
		std::vector<D3D_SHADER_MACRO> macros;
		for (const auto& [name, value] : options)
			macros.push_back({ name, value });
		macros.push_back({ vertex ? "VSHADER" : "PSHADER", "" });
		macros.push_back({ "WINPC", "" });
		macros.push_back({ "DX11", "" });
		macros.push_back({});
		ComPtr<ID3DBlob> code, errors;
		if (FAILED(D3DCompileFromFile((root / file).c_str(), macros.data(), &includes, entry, vertex ? "vs_5_0" : "ps_5_0",
				D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors)))
			throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) : entry);
		return code;
	}

	ComPtr<ID3D11PixelShader> SkyrimComposite(ID3D11Device* device, const Path& root, bool flare)
	{
		Defines options{ { "HAS_GLARE", "" }, { "HAS_PHYSICAL_LENS", "" }, { "ENABLE_LL", "" } };
		if (flare)
			options.emplace_back("HAS_LENS_FLARE", "");
		const auto code = SkyrimCode(root, "PostProcessing/Composite/composite.ps.hlsl", "PSComposite", false, options);
		ComPtr<ID3D11ShaderReflection> reflection;
		Verify(D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_PPV_ARGS(&reflection)));
		D3D11_SHADER_INPUT_BIND_DESC binding{};
		Verify(reflection->GetResourceBindingDescByName("DiffractionParameters", &binding));
		if (binding.Type != D3D_SIT_CBUFFER || binding.BindPoint != 4)
			throw std::runtime_error("Skyrim diffraction constants moved");
		ComPtr<ID3D11PixelShader> shader;
		Verify(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader));
		return shader;
	}

	struct Optics
	{
		Passes commands;
		Path root;
		bool skyrim, hardware;
		ComPtr<ID3D11SamplerState> border, clamp;
		ComPtr<ID3D11ComputeShader> trace, area;
		ComPtr<ID3D11ShaderResourceView> ghostAtlas;
		ComPtr<ID3D11PixelShader> composite, withFlare;
		std::vector<Snapshot> images;

		Optics(Passes test, Path shaders, bool reference, bool realDevice) :
			commands(test), root(std::move(shaders)), skyrim(reference), hardware(realDevice)
		{
			commands.context->ClearState();
			commands.Triangle(root);
			const Defines ll{ { "ENABLE_LL", "1" } };
			trace = commands.Compute(root, "PostProcessing/PhysicalLensImaging/trace.cs.hlsl", "BuildCameraMaps", ll);
			area = commands.Compute(root, "PostProcessing/PhysicalLensFlare/area.resolve.cs.hlsl", "ResolveArea", ll);
			if (skyrim) {
				composite = SkyrimComposite(commands.device, root, false);
				withFlare = SkyrimComposite(commands.device, root, true);
			} else {
				const auto code = Passes::Code(root, Path(FO4CS_TEST_SHADER_DIR) / "Optics.hlsl", "ps_5_0", "PSOptics", ll);
				ComPtr<ID3D11ShaderReflection> reflection;
				Verify(D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_PPV_ARGS(&reflection)));
				D3D11_SHADER_INPUT_BIND_DESC binding{};
				Verify(reflection->GetResourceBindingDescByName("PostLensSampler", &binding));
				if (binding.Type != D3D_SIT_SAMPLER || binding.BindPoint != cs::render::kLensSamplerSlot.first)
					throw std::runtime_error("Wrong physical lens sampler binding");
				Verify(commands.device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &composite));
				withFlare = composite;
				commands.Constants(cs::render::kFO4SharedDataSlot, cs::render::FO4SharedDataCB{});
			}
			D3D11_SAMPLER_DESC desc{};
			desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
			desc.MaxAnisotropy = 1;
			desc.MaxLOD = D3D11_FLOAT32_MAX;
			desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
			Verify(commands.device->CreateSamplerState(&desc, &border));
			desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			Verify(commands.device->CreateSamplerState(&desc, &clamp));
			commands.context->CSSetSamplers(0, 1, border.GetAddressOf());
			if (!skyrim) {
				// Both game editions use s0 and s1 in opposite roles. Point
				// wrapping exposes any accidental dependency on either slot.
				desc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
				desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
				ComPtr<ID3D11SamplerState> wrong;
				Verify(commands.device->CreateSamplerState(&desc, &wrong));
				ID3D11SamplerState* game[]{ wrong.Get(), wrong.Get() };
				commands.context->PSSetSamplers(0, 2, game);
				std::printf("Optics PS sampler s%u with point wrap in both game slots\n", cs::render::kLensSamplerSlot.first);
			}
			struct
			{
				cs::render::SharedDataCB data{};
				Pixel loadedArea{};
			} frame;
			frame.data.PreExposure = frame.data.RcpPreExposure = 1.f;
			frame.data.BufferDim = { w, h, 1.f / w, 1.f / h };
			commands.Constants(cs::render::kSharedDataSlot, frame);
		}

		template <class T>
		void Save(const std::string& label, const std::vector<T>& pixels)
		{
			auto& values = images.emplace_back(Snapshot{ label, {} }).values;
			values.reserve(pixels.size() * sizeof(T) / sizeof(float));
			for (const auto& pixel : pixels) {
				if constexpr (std::is_arithmetic_v<T>)
					values.push_back(float(pixel));
				else
					values.insert(values.end(), pixel.begin(), pixel.end());
			}
			for (float value : values)
				if (!std::isfinite(value))
					throw std::runtime_error(label + " contains a non-finite sample");
		}

		template <class T>
		std::vector<T> Read(ID3D11ShaderResourceView* view, UINT width, UINT height, DXGI_FORMAT format) const
		{
			if (!view)
				throw std::runtime_error("Missing physical glare view");
			ComPtr<ID3D11Resource> resource;
			view->GetResource(&resource);
			Surface snapshot(commands.device, width, height, format, 0);
			commands.context->CopyResource(snapshot.texture.Get(), resource.Get());
			return snapshot.Read<T>(commands.context);
		}

		static Pixel Chart(UINT x, UINT y)
		{
			if ((x >= w / 2 - 4 && x <= w / 2 + 4 && y >= h / 2 - 4 && y <= h / 2 + 4) || (x < 4 && y < 5))
				return emitter;
			return { float(x) / 128, float(y) / 128, .125f, 1 };
		}

		void CheckMappedGlare()
		{
			auto* ctx = commands.context;
			Bands map(commands.device, w + 1, h + 1, rgba);
			std::vector<Pixel> table(map.width * map.height);
			for (UINT c = 0; c < 3; ++c) {
				for (UINT i = 0; i < table.size(); ++i)
					table[i] = { (float(i % map.width) + 4 + c) / w, float(i / map.width) / h, 1.f / (1u << c), 1 };
				ctx->UpdateSubresource(map.texture.Get(), c, nullptr, table.data(), map.width * UINT(sizeof(Pixel)), 0);
			}
			constexpr UINT centre = w * h / 2;
			std::vector<Pixel> input(w * h, { .25f, .25f, .25f, 1 }), correction(w * h);
			input[centre] = { 2, 2, 2, 1 };
			correction[centre] = { -.5f, -.25f, -.125f, 1 };
			correction[centre + 1] = { .5f, .25f, .125f, 1 };
			const D3D11_SUBRESOURCE_DATA source{ input.data(), w * sizeof(Pixel) }, delta{ correction.data(), w * sizeof(Pixel) };
			const Surface scene(commands.device, w, h, rgba, 0, &source);
			const Surface glare(commands.device, w, h, rgba, 0, &delta);
			const Surface result(commands.device, w, h, rgba, D3D11_BIND_RENDER_TARGET);
			ctx->PSSetSamplers(cs::render::kLensSamplerSlot.first, 1, clamp.GetAddressOf());
			ID3D11ShaderResourceView* views[]{ map.srv.Get(), glare.srv.Get() };
			ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first + 2, 2, views);
			const Storage tiles(commands.device, std::vector<UINT>(cols * rows, 0u));
			ctx->PSSetShaderResources(91, 1, tiles.srv.GetAddressOf());
			for (const bool wave : { false, true }) {
				SetWave(true, wave);
				commands.Draw(composite.Get(), result, scene.srv.Get());
				const auto image = result.Read<Pixel>(ctx);
				for (UINT c = 0; c < 3; ++c) {
					const UINT shifted = centre - 4 - c;
					const float gain = 1.f / (1u << c);
					Expect(image[centre][c], .25f * gain, .0001, "Glare at old position");
					Expect(image[shifted][c], (2 + correction[centre][c]) * gain, .0001, "Mapped emitter");
					Expect(image[shifted + 1][c], (.25f + correction[centre + 1][c]) * gain, .0001, "Mapped halo");
				}
			}
			ID3D11ShaderResourceView* empty[2]{};
			ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first + 2, 2, empty);
			ctx->PSSetShaderResources(91, 1, empty);
			SetWave(false, false);
			std::printf("Glare correction follows all three shifted camera bands with and without wave mapping\n");
		}

		// Feed the real threshold result through a controlled transfer function.
		// This separates padding and signed redistribution from FFT round-off.
		void CheckGlareTransfer()
		{
			const auto extract = commands.Compute(root, "FO4/PostProcessing/PhysicalGlare/threshold.cs.hlsl", "CS_Threshold");
			const auto compose = commands.Compute(root, "FO4/PostProcessing/PhysicalGlare/composite.cs.hlsl", "CS_Composite");
			constexpr UINT n = 128;
			auto* device = commands.device;
			auto* ctx = commands.context;
			const Surface r(device, n, n, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			const Surface g(device, n, n, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			const Surface b(device, n, n, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			const auto run = [&](float pad, float intensity, float spread, UINT height = 0, float field = -1, UINT width = 0, UINT phase = 1) {
				const UINT borderSize = UINT(n * pad);
				const UINT dim = n - 2 * borderSize;
				if (!width)
					width = dim;
				if (!height)
					height = width;
				const UINT px = 4 + (phase & 1), py = height / 2 + (phase >> 1);
				const UINT centre = width * py + px;
				const auto overlap = [dim](UINT cell, UINT pixel, UINT extent) {
					const auto start = std::max(cell * extent, pixel * dim);
					const auto end = std::min((cell + 1) * extent, (pixel + 1) * dim);
					return end > start ? float(end - start) / extent : 0.f;
				};
				std::vector<Pixel> scene(width * height, { std::max(field, 0.f), 0, .5f, 1 });
				if (field < 0)
					scene[centre][0] = 2;
				const D3D11_SUBRESOURCE_DATA source{ scene.data(), UINT(width * sizeof(Pixel)) };
				const Surface input(device, width, height, rgba, 0, &source);
				std::array<Pixel, 16> cb{};
				cb[0] = { 1, intensity };
				cb[2] = { std::bit_cast<float>(n), pad, float(width), float(height) };
				commands.Constants(1, cb);
				ID3D11UnorderedAccessView* channels[]{ r.uav.Get(), g.uav.Get(), b.uav.Get() };
				ctx->CSSetShader(extract.Get(), nullptr, 0);
				ctx->CSSetShaderResources(0, 1, input.srv.GetAddressOf());
				ctx->CSSetUnorderedAccessViews(0, 3, channels, nullptr);
				ctx->Dispatch(n / 8, n / 8, 1);
				ID3D11UnorderedAccessView* clear[3]{};
				ctx->CSSetUnorderedAccessViews(0, 3, clear, nullptr);
				const auto grid = r.Read<Pair>(ctx);
				std::vector<Pixel> packed(n * n);
				for (UINT i = 0; i < n * n; ++i) {
					const auto x = i % n, y = i / n;
					const bool live = x >= borderSize && x < borderSize + dim && y >= borderSize && y < borderSize + dim;
					float value = 0;
					if (live)
						value = field >= 0 ? std::max(0.f, field - 1) : overlap(x - borderSize, px, width) * overlap(y - borderSize, py, height);
					Expect(grid[i][0], value, 2e-6, "Area of thresholded source");
					packed[i][0] += (1 - spread) * grid[i][0];
					if (x + 1 < n)
						packed[i + 1][0] += spread * grid[i][0];
				}
				const D3D11_SUBRESOURCE_DATA data{ packed.data(), n * sizeof(Pixel) };
				const Surface inverse(device, n, n, rgba, 0, &data);
				const Surface result(device, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
				commands.Dispatch(compose.Get(), result, 8, input.srv.Get(), inverse.srv.Get());
				const auto half = result.Read<Half>(ctx);
				std::vector<float> correction;
				double total = 0;
				for (UINT i = 0; i < width * height; ++i) {
					using DirectX::PackedVector::XMConvertHalfToFloat;
					const auto red = XMConvertHalfToFloat(half[i][0]);
					if (!std::isfinite(red) || scene[i][0] + red < 0 || XMConvertHalfToFloat(half[i][1]) || XMConvertHalfToFloat(half[i][2]))
						throw std::runtime_error("Invalid reconstructed glare");
					correction.push_back(red);
					total += scene[i][0] + red;
				}
				std::printf("Glare transfer %ux%u pad %.5f gain %.2f spread %.2f left/centre/right %.6f %.6f %.6f total %.7g\n",
					width, height, pad, intensity, spread, correction[centre - 1], correction[centre], correction[centre + 1], total);
				if (width == dim && height == dim) {
					for (UINT i = 0; i < width * height; ++i) {
						const float expected = i == centre ? -std::min(1.f, intensity * spread) : i == centre + 1 ? intensity * spread :
						                                                                                            0;
						Expect(correction[i], expected, 2e-5, "Signed glare transfer");
					}
				}
				if (field < 0 && intensity <= 1)
					Expect(total, 2, .0015, "Scene plus glare");
				return correction;
			};
			for (float intensity : { 0.f, .25f, 1.f, 2.f })
				run(0, intensity, .5f);
			run(0, 2, 1);
			run(0, 1, 0, 0, 0);
			run(0, 1, 0, 0, 2);
			run(0, 1, 0, 0, 65504);
			for (float pad : { 0.f, .25f, .09375f, .1f })
				run(pad, 1, 0);
			// Exercise every sampling phase, fractional padding, partial groups
			// and reductions or enlargements along either screen axis.
			for (UINT phase = 0; phase < 4; ++phase) {
				run(0, 1, .5f, 256, -1, 256, phase);
				run(0, 1, 0, 128, -1, 256, phase);
				run(.1f, 1, .5f, 131, -1, 257, phase);
				run(.1f, 1, .5f, 53, -1, 193, phase);
			}
			for (UINT height : { 37u, 73u })
				if (run(.09375f, 1, 0, height) != run(.1f, 1, 0, height))
					throw std::runtime_error("Equal integer padding produced different glare");
		}

		// Integrate the two box filters in double precision. Compare the
		// full non-square field, including the crop next to both borders.
		static void CheckReconstruction(const std::vector<Pixel>& packed, const std::vector<Pixel>& output,
			UINT n, UINT dim, float threshold, float intensity)
		{
			const auto weight = [](double t, double d) {
				const auto square = [](double v) { return v > 0 ? v * v : 0.; };
				return (square(t) - square(t - d) - square(t - (1 - d))) / (2 * d * (1 - d));
			};
			const auto sample = [&](int x, int y, UINT c) {
				const int p = int(n - dim) / 2;
				return packed[(std::clamp(y, 0, int(dim) - 1) + p) * n + std::clamp(x, 0, int(dim) - 1) + p][c];
			};
			const double dx = double(dim) / w, dy = double(dim) / h;
			if (dx >= 1 || dy >= 1)
				throw std::runtime_error("Glare reconstruction chart must enlarge both axes");
			Triple transmitted{}, sum{}, magnitude{};
			const UINT pad = (n - dim) / 2;
			for (UINT y = pad; y < pad + dim; ++y)
				for (UINT x = pad; x < pad + dim; ++x)
					for (UINT c = 0; c < 3; ++c)
						transmitted[c] += std::max(0.f, packed[y * n + x][c]) / (dx * dy);
			for (UINT y = 0; y < h; ++y)
				for (UINT x = 0; x < w; ++x) {
					const double u = (x + .5) * dx - .5, v = (y + .5) * dy - .5;
					const int i = int(std::floor(u)), j = int(std::floor(v));
					const double fx = weight(u - i, dx), fy = weight(v - j, dy);
					for (UINT c = 0; c < 3; ++c) {
						const double top = (1 - fx) * sample(i, j, c) + fx * sample(i + 1, j, c);
						const double bottom = (1 - fx) * sample(i, j + 1, c) + fx * sample(i + 1, j + 1, c);
						const double light = std::max(0., (1 - fy) * top + fy * bottom);
						const double bright = std::max(0.f, Chart(x, y)[c] - threshold);
						const double value = output[y * w + x][c];
						const double expected = (light - bright) * intensity;
						Expect(value, expected, .001 * std::abs(expected) + .00005, "Glare reconstruction");
						transmitted[c] -= bright;
						sum[c] += value;
						magnitude[c] += std::abs(value);
					}
				}
			for (UINT c = 0; c < 3; ++c)
				Expect(sum[c], transmitted[c] * intensity, .001 * magnitude[c] + .01, "Cropped glare energy");
		}

		void CheckAlignedGlare(const Settings& s)
		{
			// Identical texel centres isolate the PSF and FFT from the
			// intentional change to reduction and reconstruction.
			const UINT n = s.FFTResolution, dim = n - 2 * UINT(float(n) * s.PaddingRatio);
			std::vector<Pixel> input(dim * dim);
			for (UINT i = 0; i < input.size(); ++i)
				input[i] = Chart(i % dim, i / dim);
			const D3D11_SUBRESOURCE_DATA source{ input.data(), dim * UINT(sizeof(Pixel)) };
			const Surface scene(commands.device, dim, dim, rgba, 0, &source);
			PhysicalGlare glare(root, skyrim);
			const auto view = glare.Draw(commands.context, scene.srv.Get(), s, s.ResolveOptics(1), dim, dim);
			Save("aligned-IFFT", Read<Pixel>(glare.Packed(), n, n, rgba));
			const auto half = Read<Half>(view, dim, dim, DXGI_FORMAT_R16G16B16A16_FLOAT);
			std::vector<Pixel> image(dim * dim);
			for (UINT i = 0; i < half.size(); ++i)
				for (UINT c = 0; c < 4; ++c)
					image[i][c] = DirectX::PackedVector::XMConvertHalfToFloat(half[i][c]);
			Save("aligned-FP16", image);
		}

		ComPtr<ID3D11ShaderResourceView> Glare(const Surface& scene)
		{
			PhysicalGlare glare(root, skyrim);
			Settings s;
			s.physical_glare = true;
			s.FollowGameCamera = false;
			s.GlareIntensity = .25f;
			s.ApertureBlades = 5;
			s.FFTResolution = 128;
			s.TearFilmStrength = 0;
			CheckAlignedGlare(s);
			ComPtr<ID3D11ShaderResourceView> view;
			const auto draw = [&](std::string name) {
				view = glare.Draw(commands.context, scene.srv.Get(), s, s.ResolveOptics(float(w) / h), w, h);
				const UINT n = s.FFTResolution, dim = n - 2 * UINT(float(n) * s.PaddingRatio);
				const auto packed = Read<Pixel>(glare.Packed(), n, n, rgba);
				Save("glare-IFFT-" + name, packed);

				// The DC-normalised inverse transform must preserve each channel's
				// extracted energy over the entire padded grid, before clipping.
				Triple expected{}, actual{};
				const float threshold = std::exp2(s.GlareThresholdEV - 3.f);
				const UINT sw = skyrim ? dim : w, sh = skyrim ? dim : h;
				const double area = double(dim * dim) / (sw * sh);
				for (UINT y = 0; y < sh; ++y)
					for (UINT x = 0; x < sw; ++x) {
						const auto colour = Chart((2 * x + 1) * w / (2 * sw), (2 * y + 1) * h / (2 * sh));
						for (UINT c = 0; c < 3; ++c)
							expected[c] += std::max(0.f, colour[c] - threshold) * area;
					}
				for (const auto& pixel : packed) {
					Expect(pixel[3], 1, 0, "Packed alpha");
					for (UINT c = 0; c < 3; ++c)
						actual[c] += pixel[c];
				}
				for (UINT c = 0; c < 3; ++c)
					Expect(actual[c], expected[c], 2e-4 * expected[c], "Glare IFFT energy");

				const auto half = Read<Half>(view.Get(), w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
				std::vector<Pixel> output(w * h);
				double outside = 0, removed = 0;
				for (UINT i = 0; i < w * h; ++i) {
					auto& pixel = output[i];
					for (UINT c = 0; c < 4; ++c)
						pixel[c] = DirectX::PackedVector::XMConvertHalfToFloat(half[i][c]);
					Expect(pixel[3], 1, 0, "Glare alpha");
					for (UINT c = 0; c < 3; ++c) {
						if (pixel[c] < -std::max(0.f, Chart(i % w, i / w)[c] - threshold) || (!expected[c] && pixel[c] != 0))
							throw std::runtime_error("Invalid glare contribution");
						if (Chart(i % w, i / w) != emitter)
							outside += pixel[c];
						else if (pixel[c] < 0)
							removed -= pixel[c];
					}
				}
				Save("glare-FP16-" + name, output);
				if (!skyrim)
					CheckReconstruction(packed, output, n, dim, threshold, s.GlareIntensity);
				if (expected[0] && outside <= 0)
					throw std::runtime_error("No glare outside the emitters");
				if (!skyrim && expected[0] && removed <= 0)
					throw std::runtime_error("No glare removed from the emitters");
				std::printf("Optics energy %s input %.0f %.0f %.0f IFFT %.9g %.9g %.9g outside %.9g\n",
					name.c_str(), expected[0], expected[1], expected[2], actual[0], actual[1], actual[2], outside);
				return output;
			};
			const auto original = draw("pentagon");
			s.ApertureRotation = 17;
			if (original == draw("rotation"))
				throw std::runtime_error("Aperture rotation ignored");
			s.ApertureRotation = 0;
			s.FStop = 8;
			if (original == draw("f8"))
				throw std::runtime_error("Aperture size ignored");
			s.FStop = 2.8f;
			s.ApertureMode = 1;
			if (original == draw("pupil"))
				throw std::runtime_error("Pupil geometry ignored");
			s.ApertureMode = 0;
			s.GlareThresholdEV = 12;
			draw("cutoff");
			s.GlareThresholdEV = 8;
			if (original != draw("restored"))
				throw std::runtime_error("Glare cache changed restored output");
			return view;
		}

		void GlareInputs()
		{
			PhysicalGlare glare(root, skyrim);
			Settings s;
			s.physical_glare = true;
			s.FFTResolution = 128;
			s.GlareIntensity = .25f;
			s.GlareThresholdEV = 8;
			s.TearFilmStrength = 0;
			const auto draw = [&](float scale, bool invalid) {
				std::vector<Pixel> pixels(w * h);
				for (UINT i = 0; i < w * h; ++i) {
					auto p = Chart(i % w, i / w);
					for (UINT k = 0; k < 3; ++k)
						p[k] *= scale;
					pixels[i] = p;
				}
				if (invalid) {
					pixels[11][0] = std::numeric_limits<float>::infinity();
					pixels[13][1] = std::numeric_limits<float>::quiet_NaN();
					pixels[17][2] = -std::numeric_limits<float>::infinity();
				}
				const D3D11_SUBRESOURCE_DATA init{ pixels.data(), w * sizeof(Pixel) };
				const Surface scene(commands.device, w, h, rgba, 0, &init);
				struct
				{
					cs::render::SharedDataCB data{};
					Pixel padding{};
				} frame;
				frame.data.BufferDim = { w, h, 1.f / w, 1.f / h };
				frame.data.PreExposure = scale;
				frame.data.RcpPreExposure = 1.f / scale;
				commands.Constants(cs::render::kSharedDataSlot, frame);
				auto* correction = glare.Draw(commands.context, scene.srv.Get(), s, s.ResolveOptics(float(w) / h), w, h);
				auto packed = Read<Pixel>(glare.Packed(), s.FFTResolution, s.FFTResolution, rgba);
				const auto half = Read<Half>(correction, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
				for (const auto& pixel : half)
					packed.push_back({ DirectX::PackedVector::XMConvertHalfToFloat(pixel[0]),
						DirectX::PackedVector::XMConvertHalfToFloat(pixel[1]), DirectX::PackedVector::XMConvertHalfToFloat(pixel[2]), 1 });
				for (auto& pixel : packed)
					for (UINT k = 0; k < 3; ++k)
						pixel[k] /= scale;
				return packed;
			};
			const auto reference = draw(1, false);
			if (draw(2, false) != reference || draw(.5f, false) != reference)
				throw std::runtime_error("Glare changed scene units with storage scale");
			if (draw(1, true) != reference)
				throw std::runtime_error("Invalid radiance entered the glare FFT or signed correction");
			std::printf("Optics glare storage and finite-input checks passed for %zu samples\n", reference.size() * 3);
		}

		void PupilClock(const Surface& scene)
		{
			Settings s;
			s.physical_glare = true;
			s.FollowGameCamera = false;
			s.GlareIntensity = .25f;
			s.ApertureMode = 1;
			s.FFTResolution = 128;
			s.TearFilmStrength = .78f;
			PhysicalGlare timed(root, skyrim), continuous(root, skyrim);
			const auto draw = [&](PhysicalGlare& glare, float dt) {
				return glare.Draw(commands.context, scene.srv.Get(), s, s.ResolveOptics(float(w) / h), w, h, dt);
			};
			const auto packed = [&](PhysicalGlare& glare, float dt) {
				if (!draw(glare, dt))
					throw std::runtime_error("Missing pupil glare output");
				return Read<Pixel>(glare.Packed(), s.FFTResolution, s.FFTResolution, rgba);
			};

			// Exact binary frame intervals let us compare the complete FP32 inverse transform.
			const auto start = packed(timed, 0);
			const auto first = packed(timed, .125f);
			if (first == start || packed(timed, 0) != first)
				throw std::runtime_error("Pupil ignored the elapsed or paused frame interval");
			s.ApertureMode = 0;
			draw(timed, .5f);
			s.ApertureMode = 1;
			s.TearFilmStrength = 0;
			draw(timed, .5f);
			s.TearFilmStrength = .78f;
			s.physical_glare = false;
			timed.ReleaseTargets();
			if (timed.Packed() || draw(timed, .5f))
				throw std::runtime_error("Disabled pupil retained a target");
			s.physical_glare = true;
			ComPtr<ID3D11Buffer> shared;
			commands.context->PSGetConstantBuffers(cs::render::kSharedDataSlot, 1, &shared);
			ID3D11Buffer* missing = nullptr;
			commands.context->PSSetConstantBuffers(cs::render::kSharedDataSlot, 1, &missing);
			const auto skipped = draw(timed, .5f);
			commands.context->PSSetConstantBuffers(cs::render::kSharedDataSlot, 1, shared.GetAddressOf());
			if (skipped || packed(timed, 0) != first)
				throw std::runtime_error("Inactive pupil advanced or lost its clock");

			s.FFTResolution = 256;
			if (packed(timed, .125f) != packed(continuous, .25f))
				throw std::runtime_error("FFT resize restarted the pupil clock");
			s.GlareIntensity = 0;
			timed.ReleaseTargets();
			if (draw(timed, .125f) || timed.Packed())
				throw std::runtime_error("Invisible pupil allocated FFT targets");
			s.GlareIntensity = .25f;
			s.FFTResolution = 128;
			if (packed(timed, 0) != packed(continuous, .125f))
				throw std::runtime_error("Invisible pupil lost its frame interval");
			std::printf("Optics pupil clock resumed at 0.125 s, resized at 0.25 s and restored at 0.375 s\n");
		}

		void Film()
		{
			const auto film = commands.Compute(root, "PostProcessing/PhysicalGlare/tearfilm.cs.hlsl", "CS_TearFilm");
			const Surface base(commands.device, 64, 64, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			const Surface result(commands.device, 64, 64, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_UNORDERED_ACCESS);
			commands.context->ClearUnorderedAccessViewFloat(base.uav.Get(), Pixel{ 1 }.data());
			const auto sample = [&](const char* name, float time, float strength) {
				std::array<Pixel, 8> filmData{};
				filmData[2] = { std::bit_cast<float>(64u), .25f, 64, 64 };
				filmData[3][3] = .4f;
				filmData[6] = { 0, 0, strength, 2 };
				filmData[7] = { std::bit_cast<float>(8u), time };
				commands.Constants(1, filmData);
				commands.Dispatch(film.Get(), result, 8, base.srv.Get());
				const auto values = result.Read<Pair>(commands.context);
				Save(name, values);
				for (const auto& v : values) {
					Expect(v[0] * v[0] + v[1] * v[1], 1, 2e-5, "Tear film changed energy");
					if (!strength && v != Pair{ 1, 0 })
						throw std::runtime_error("Tear film changed while disabled");
				}
				if (values[32 * 64 + 32] != Pair{ 1, 0 })
					throw std::runtime_error("Tear film changed the aperture centre");
				return values;
			};
			sample("film-off", 0, 0);
			const auto first = sample("film-start", 0, .78f);
			if (first == sample("film-later", 1.25f, .78f) || first != sample("film-reset", 0, .78f))
				throw std::runtime_error("Tear film phase does not follow the supplied clock");
		}

		void Propagate(ID3D11ComputeShader* pass, ID3D11ShaderResourceView* input,
			ID3D11UnorderedAccessView* output, UINT slot, UINT x, UINT y, UINT z = 1) const
		{
			auto* ctx = commands.context;
			ctx->CSSetShaderResources(1, 1, &input);
			ctx->CSSetUnorderedAccessViews(slot, 1, &output, nullptr);
			ctx->CSSetShader(pass, nullptr, 0);
			ctx->Dispatch(x, y, z);
			ID3D11UnorderedAccessView* empty{};
			ctx->CSSetUnorderedAccessViews(slot, 1, &empty, nullptr);
			ID3D11ShaderResourceView* clear{};
			ctx->CSSetShaderResources(1, 1, &clear);
		}

		Bands MaxDensity(const Bands& field, const std::vector<Pixel>& atlas)
		{
			constexpr auto file = "PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl";
			const auto build = commands.Compute(root, file, "BuildWaveMax");
			const auto reduce = commands.Compute(root, file, "ReduceWaveMax");
			Bands maxima(commands.device, 64, 64, DXGI_FORMAT_R32_FLOAT, 7);
			ComPtr<ID3D11ShaderResourceView> input = field.srv;
			for (UINT mip = 0; mip < 7; ++mip) {
				const UINT size = 64 >> mip, groups = mip ? (size + 7) / 8 : size;
				D3D11_UNORDERED_ACCESS_VIEW_DESC out{};
				maxima.uav->GetDesc(&out);
				out.Texture2DArray.MipSlice = mip;
				ComPtr<ID3D11UnorderedAccessView> target;
				Verify(commands.device->CreateUnorderedAccessView(maxima.texture.Get(), &out, &target));
				Propagate(mip ? reduce.Get() : build.Get(), input.Get(), target.Get(), 3, groups, groups, 3);
				const auto peak = maxima.Read<float>(commands, mip);
				Save("peak-" + std::to_string(mip), peak);
				// Every culling level must cover the maximum density of its full
				// footprint. Compute this directly from the blue atlas channel.
				std::vector<float> expected(peak.size());
				for (UINT i = 0; i < atlas.size(); ++i) {
					auto& v = expected.at(((i / 512) >> (mip + 3)) * size + ((i % 512) >> (mip + 3)));
					v = std::max(v, atlas[i][2]);
				}
				if (peak != expected)
					throw std::runtime_error("Wave culling lost a density maximum");
				D3D11_SHADER_RESOURCE_VIEW_DESC next{};
				maxima.srv->GetDesc(&next);
				next.Texture2DArray.MostDetailedMip = mip;
				next.Texture2DArray.MipLevels = 1;
				Verify(commands.device->CreateShaderResourceView(maxima.texture.Get(), &next, input.ReleaseAndGetAddressOf()));
			}
			return maxima;
		}

		void Execute(ID3D11ComputeShader* cs, std::array<ID3D11ShaderResourceView*, 7> inputs,
			std::array<ID3D11UnorderedAccessView*, 6> outputs, ID3D11Buffer* args = nullptr, UINT offset = 0)
		{
			auto* ctx = commands.context;
			ctx->CSSetShaderResources(0, 7, inputs.data());
			ctx->CSSetUnorderedAccessViews(0, 6, outputs.data(), nullptr);
			ctx->CSSetShader(cs, nullptr, 0);
			if (args)
				ctx->DispatchIndirect(args, offset);
			else
				ctx->Dispatch(1, 1, 1);
			inputs.fill(nullptr);
			outputs.fill(nullptr);
			ctx->CSSetUnorderedAccessViews(0, 6, outputs.data(), nullptr);
			ctx->CSSetShaderResources(0, 7, inputs.data());
		}

		void CheckLensExposure()
		{
			auto* device = commands.device;
			auto* ctx = commands.context;
			const auto file = skyrim ? "PostProcessing/PhysicalLensFlare/flare.cs.hlsl" : "FO4/PostProcessing/PhysicalLensFlare/flare.cs.hlsl";
			const auto extract = commands.Compute(root, file, "Extract");
			const auto prepare = commands.Compute(root, file, "PrepareRegions");
			const auto split = commands.Compute(root, file, "ExtractLayers");
			const auto select = commands.Compute(root, file, "SelectSources");
			const auto project = commands.Compute(root, "FO4/PostProcessing/PhysicalLensImaging/diffraction_sources.cs.hlsl", "BuildWaveSources");
			const auto meterPS = commands.Pixel(root, Path(FO4CS_TEST_SHADER_DIR) / "Exposure.hlsl", "PSLensMeter", { { "ENABLE_LL", "1" } });
			constexpr UINT width = 64, height = 36, count = width * height;
			constexpr UINT lights[]{ 10 * width + 10, 18 * width + 32, 26 * width + 54 };
			std::vector<Pixel> pixels(count);
			for (UINT i = 0; i < std::size(lights); ++i) {
				const float l = 2.f * (i + 1);
				pixels[lights[i]] = { l, l, l, 1 };
			}
			Pixel avg{ .5f }, params{ .25f, .1f, .18f };
			const D3D11_SUBRESOURCE_DATA sceneData{ pixels.data(), width * sizeof(Pixel) }, avgData{ &avg, sizeof(Pixel) };
			const Surface scene(device, width, height, rgba, 0, &sceneData);
			const Surface average(device, 1, 1, rgba, 0, &avgData);
			const Surface output(device, width, height, rgba, D3D11_BIND_RENDER_TARGET);
			const Storage adaptation(device, std::vector<float>{ .125f });
			using Source = std::array<Pixel, 2>;
			const Storage candidates(device, std::vector<Source>(2 * count)), selected(device, std::vector<Source>(16));
			const Storage regions(device, std::vector<Pixel>(count));
			std::vector<Source> source(16);
			source[0] = { Pixel{ 1.f / count, 0, 0, 0 }, Pixel{ .5f, .5f, 0, 0 } };
			const Storage point(device, source), projected(device, std::vector<Pixel>(16 * 7));
			std::vector<Pixel> weights(12);
			weights[3][3] = .1f;
			const Storage kernel(device, weights);
			lens::DiffractionParameters wave{};
			wave.imageWidth = width;
			wave.imageHeight = height;
			wave.enabled = 1;
			wave.starburst = {};
			for (auto& scale : wave.sampling)
				scale = { .1f, .1f };

			ComPtr<ID3D11DeviceContext> deferred;
			Verify(device->CreateDeferredContext(0, &deferred));
			constexpr float key = .18f, full = key / .125f;
			const auto check = [&](const char* name, float target, float strength, bool outdoor, float gain,
								   float manual = -1.f, bool badLimits = false, bool game = true, float compensation = 1.f) {
				const bool automatic = target > 0;
				glass::Parameters lens{};
				lens.width = width;
				lens.height = height;
				lens.autoExposure = float(automatic);
				lens.manualExposure = manual >= 0 ? manual : 1;
				lens.threshold = key * 8;
				std::array<Pixel, 5> meter{};
				meter[0] = { 0, 0, .125f, 1 };
				meter[1][1] = compensation;
				meter[2][1] = target;
				meter[3] = { strength, float(outdoor) };
				commands.Constants(3, meter);
				std::array<Pixel, 5> cinematic{};
				cinematic[1] = params;
				if (badLimits)
					cinematic[1][1] = .5f;
				commands.Constants(2, cinematic);
				std::array<Pixel, 5> local{};
				if (manual >= 0) {
					local[0][0] = manual;
					local[3] = { std::bit_cast<float>(width), std::bit_cast<float>(height) };
				}
				commands.Constants(8, local);
				auto* measured = automatic ? adaptation.srv.Get() : nullptr;
				auto* image = game ? average.srv.Get() : nullptr;
				ctx->PSSetShaderResources(2, 1, &image);
				ctx->PSSetShaderResources(64, 1, &measured);
				ComPtr<ID3D11Buffer> meterCB, localCB;
				ctx->PSGetConstantBuffers(3, 1, &meterCB);
				if (manual >= 0)
					ctx->PSGetConstantBuffers(8, 1, &localCB);
				const LensExposure exposure{ measured, meterCB.Get(), localCB.Get() };
				exposure.BindGame(ctx, deferred.Get());
				auto* command = deferred.Get();
				const Passes lensPasses{ device, command };
				lensPasses.Constants(0, lens);
				auto* exposureCB = automatic ? meterCB.Get() : nullptr;
				command->CSSetConstantBuffers(1, 1, &exposureCB);
				command->CSSetShaderResources(0, 1, scene.srv.GetAddressOf());
				command->CSSetShaderResources(5, 1, &measured);
				command->CSSetUnorderedAccessViews(0, 1, candidates.uav.GetAddressOf(), nullptr);
				command->CSSetUnorderedAccessViews(4, 1, regions.uav.GetAddressOf(), nullptr);
				const auto dispatch = [&](ID3D11ComputeShader* shader, UINT x = 1, UINT y = 1) {
					command->CSSetShader(shader, nullptr, 0);
					command->Dispatch(x, y, 1);
				};
				dispatch(extract.Get(), width, height);
				dispatch(prepare.Get());
				dispatch(split.Get(), width, height);
				command->CSSetUnorderedAccessViews(1, 1, selected.uav.GetAddressOf(), nullptr);
				dispatch(select.Get());

				lensPasses.Constants(2, wave);
				ID3D11UnorderedAccessView* writes[5]{ projected.uav.Get() };
				command->CSSetUnorderedAccessViews(0, 5, writes, nullptr);
				ID3D11ShaderResourceView* inputs[]{ nullptr, point.srv.Get(), nullptr, kernel.srv.Get() };
				command->CSSetShaderResources(0, 4, inputs);
				dispatch(project.Get());
				ComPtr<ID3D11CommandList> list;
				Verify(command->FinishCommandList(FALSE, &list));
				ctx->ExecuteCommandList(list.Get(), TRUE);
				if (game) {
					commands.Draw(meterPS.Get(), output, scene.srv.Get());
					const auto exposed = output.Read<Pixel>(ctx);
					for (UINT i : lights)
						Expect(exposed[i][0], pixels[i][0] * gain, .00002, "Cinematic gain");
				}
				const auto owners = regions.Read<Pixel>(commands);
				const auto sources = selected.Read<Source>(commands);
				const float cutoff = lens.threshold / std::max(gain, 1e-20f);
				UINT active = 0;
				for (const auto& src : sources)
					active += src[0][0] > 0;
				std::printf("Lens %s gain %.7g threshold %.7g expected %.7g selected %u\n", name, gain, owners[0][0], cutoff, active);
				Expect(owners[0][0], cutoff, .00001 * std::max(1.f, cutoff), "Selected lens threshold");
				UINT expected = 0;
				for (UINT i : lights) {
					const bool lit = pixels[i][0] > cutoff;
					expected += lit;
					if ((owners[i][2] > 0 || owners[i][3] > 0) != lit)
						throw std::runtime_error("Incorrect lens source membership");
				}
				Expect(active, expected, 0, "Selected lights");
				const auto bounds = projected.Read<Pixel>(commands)[6];
				const float radius = .5f + std::clamp(std::sqrt(gain * .1f / 1e-5f), 3.2f, 825.f);
				Expect(bounds[2] - width / 2.f, radius, .0003, "Exposed diffraction radius");
			};
			check("mix", key, .35f, false, .25f * std::pow(full / .25f, .35f));
			check("full", key, 1, false, full);
			check("outdoor", key, 1, true, .25f);
			check("invalid limits", key, .35f, true, full, -1, true);
			check("camera", Settings::kCameraTarget, 1, false, Settings::kCameraTarget / .125f * 1.5f, -1, false, true, 1.5f);
			check("game", 0, 0, false, .25f);
			check("manual", 0, 0, false, .5f, .5f);
			check("black", 0, 0, false, 0, 0);
			check("no game meter", key, .35f, false, full, -1, false, false);
			check("no game manual", 0, 0, false, .5f, .5f, false, false);
			// Recorded AE average and image-space bounds. The raw gain sits
			// inside both limits, so reading a zero texel cannot pass.
			avg[0] = .072265625f;
			params = { 3.25f, 1.6f, .18f };
			ctx->UpdateSubresource(average.texture.Get(), 0, nullptr, &avg, sizeof(Pixel), 0);
			const float unclamped = key / (avg[0] + .001f);
			check("unclamped game", 0, 0, false, unclamped);
			check("unclamped mix", key, .35f, false, unclamped * std::pow(full / unclamped, .35f));
			ID3D11ShaderResourceView* none{};
			ctx->PSSetShaderResources(2, 1, &none);
			ctx->PSSetShaderResources(64, 1, &none);
			ID3D11Buffer* empty{};
			for (const auto slot : { 3u, 8u }) {
				ctx->PSSetConstantBuffers(slot, 1, &empty);
				ctx->CSSetConstantBuffers(slot, 1, &empty);
			}
		}

		void ProjectSources(const Bands& field, const Bands& peaks, const Storage& kernel, lens::DiffractionParameters params)
		{
			const auto file = skyrim ? "PostProcessing/PhysicalLensImaging/diffraction_sources.cs.hlsl" : "FO4/PostProcessing/PhysicalLensImaging/diffraction_sources.cs.hlsl";
			const auto project = commands.Compute(root, file, "BuildWaveSources");
			const auto classify = commands.Compute(root, file, "BuildWaveTiles");
			const auto entry = hardware ? "BuildWaveTail" : "PointEmitter";
			const auto source = hardware ? Path("PostProcessing/PhysicalLensImaging/diffraction_tail.cs.hlsl") :
			                               Path(FO4CS_TEST_SHADER_DIR) / "OpticsEmitter.hlsl";
			std::printf("Optics emitter %s via %s\n", skyrim ? "Skyrim" : "FO4", entry);
			const auto scatter = commands.Compute(root, source, entry);
			auto* ctx = commands.context;
			auto* device = commands.device;

			// Keep the 1080p optical scale on a small patch with a partial tile.
			// The red map compresses x, the blue map is sheared and green is identity.
			static_assert(cols <= 8 && rows <= 8);
			params.imageWidth = w;
			params.imageHeight = h;
			const Bands map(device, 2, 2, rgba);
			for (UINT band = 0; band < 3; ++band) {
				std::array<Pixel, 4> points{};
				for (UINT i = 0; i < 4; ++i) {
					const float x = float(i % 2), y = float(i / 2);
					const float u = band == 0 ? .25f + .5f * x : band == 1 ? x :
					                                                         x + .25f * (y - .5f);
					points[i] = { u, y, band == 0 ? .75f : band == 1 ? 1.f :
																	   .5f,
						0 };
				}
				ctx->UpdateSubresource(map.texture.Get(), band, nullptr, points.data(), 2 * sizeof(Pixel), 0);
			}
			constexpr float vx = 1.f / 16384, vy = vx / 2, covariance = vy / 2;
			using Source = std::array<Pixel, 2>;
			std::vector<Source> lights(16);
			lights[0] = { Pixel{ .25f, .125f, .0625f, covariance }, Pixel{ .375f, .5f, vx, vy } };
			lights[1] = lights[2] = lights[0];
			lights[1][1][2] = .01f;  // Too broad for the finite-source approximation.
			PhysicalLensOptics::Parameters optics{};
			optics.width = w;
			optics.height = h;
			optics.maxSources = 2;  // Exclude the third light even though it is valid.
			const auto weights = kernel.Read<Pixel>(commands);
			const Storage sources(device, lights), projected(device, std::vector<Pixel>(16 * 7));
			std::vector<Pixel> owners(64 * 36);
			owners[18 * 64 + 24][2] = 1;
			const Storage regions(device, owners), adaptation(device, std::vector<float>{ 4096 });
			constexpr UINT count = cols * rows;
			const Storage masks(device, std::vector<UINT>(count)), work(device, std::vector<UINT>(count));
			const Storage dispatch(device, std::vector<UINT>(4), Storage::Kind::Dispatch);
			const Bands image(device, w, h, DXGI_FORMAT_R32_FLOAT);
			const auto illuminate = [&](ID3D11ComputeShader* emitterCS, const Storage& flags, const Storage& indices, const Storage& args) {
				ctx->ClearUnorderedAccessViewFloat(image.uav.Get(), Pixel{}.data());
				// Glare uses a wrap sampler. Restore the lens's border sampler for the PSF.
				ctx->CSSetSamplers(0, 1, border.GetAddressOf());
				Execute(emitterCS, { projected.srv.Get(), flags.srv.Get(), field.srv.Get(), indices.srv.Get(), args.srv.Get() },
					{ image.uav.Get() }, args.data.Get());
				return image.Read<float>(commands);
			};

			const auto projectField = [&](bool mapped, bool automatic, float power) {
				params.enabled = mapped ? 2.f : 1.f;
				params.starburst[1] = power;
				optics.autoExposure = automatic ? 1.f : 0.f;
				commands.Constants(0, optics);
				commands.Constants(1, std::array<Pixel, 3>{ Pixel{ 0, 0, .001f, 8192 }, Pixel{ 0, 1 }, Pixel{ 0, .125f } });
				commands.Constants(2, params);
				auto* camera = mapped ? map.srv.Get() : nullptr;
				auto* average = automatic ? adaptation.srv.Get() : nullptr;
				Execute(project.Get(), { camera, sources.srv.Get(), nullptr, kernel.srv.Get(), peaks.srv.Get(), average },
					{ projected.uav.Get() });
				const UINT initial[]{ 0, 12, 0, 0 };
				ctx->UpdateSubresource(dispatch.data.Get(), 0, nullptr, initial, 0, 0);
				Execute(classify.Get(), { nullptr, camera, projected.srv.Get(), regions.srv.Get(), peaks.srv.Get(), average },
					{ nullptr, masks.uav.Get(), dispatch.uav.Get(), work.uav.Get() });
			};
			const auto run = [&](std::string name, bool mapped, bool automatic, float power) {
				projectField(mapped, automatic, power);
				const auto output = projected.Read<Pixel>(commands);
				Save("project-" + name, output);
				for (UINT c = 0; c < 3; ++c) {
					const auto& light = output[c * 2];
					const auto& variance = output[c * 2 + 1];
					const double scale = mapped ? (c == 0 ? 1.5 : c == 1 ? 1. :
																		   .5) :
					                              1.;
					const double dx = mapped ? (c == 0 ? 4 * vx : c == 1 ? vx :
																		   vx + vy / 16 - covariance / 2) :
					                           vx;
					Expect(light[0], (mapped && power > 0 && c == 0 ? .25 : .375) * w, .0001, "Projected x");
					Expect(light[1], .5 * h, .0001, "Projected y");
					Expect(light[2], lights[0][0][c] * w * h * power * weights[c * 4 + 3][2] * scale, .0001, "Projected flux");
					Expect(light[3], power > 0 ? 1 : 0, 0, "Projected validity");
					Expect(variance[0], power > 0 ? dx * w * w : 0, 1e-5, "Projected variance x");
					Expect(variance[1], power > 0 ? vy * h * h : 0, 1e-5, "Projected variance y");
					for (UINT i = 1; i < 16; ++i)
						Expect(output[i * 7 + 2 * c][3], 0, 0, "Spurious projected source");
				}

				const auto tiles = masks.Read<UINT>(commands), args = dispatch.Read<UINT>(commands);
				Save("tiles-" + name, tiles);
				Save("dispatch-" + name, args);
				std::vector<UINT> active;
				UINT cores = 0;
				for (UINT i = 0; i < count; ++i) {
					if (tiles[i] & ~0x10001u)
						throw std::runtime_error("Unexpected diffraction tile owner");
					if (tiles[i] & 1u)
						active.push_back(i);
					cores += tiles[i] >> 16;
				}
				if ((power > 0) != (cores > 0) || (!power && !active.empty()) || args[0] != active.size() ||
					args[1] != (power > 0 ? 12u : 3u) || args[2] != UINT(!active.empty()) || args[3] != active.size())
					throw std::runtime_error("Incorrect diffraction dispatch");
				// Atomic appends need not be in raster order.
				auto order = work.Read<UINT>(commands);
				order.resize(active.size());
				std::sort(order.begin(), order.end());
				if (order != active)
					throw std::runtime_error("Indirect wave work list differs from mask");

				const auto culled = illuminate(scatter.Get(), masks, work, dispatch);
				Save("rays-" + name, culled);
				// Recompute every tile without the visibility test. No omitted
				// sample may exceed the shader's exposed radiance threshold.
				std::vector<UINT> all(count);
				for (UINT i = 0; i < count; ++i)
					all[i] = i;
				const auto dense = illuminate(scatter.Get(), Storage(device, std::vector<UINT>(count, 1)), Storage(device, all),
					Storage(device, std::vector<UINT>{ count, 12, 1, count }, Storage::Kind::Dispatch));
				Save("dense-" + name, dense);
				double total = 0, lost = 0;
				for (UINT i = 0; i < dense.size(); ++i) {
					const auto tile = (i % w) / 16 + (i / w % h) / 16 * cols;
					Expect(culled[i], tiles[tile] & 1 ? dense[i] : 0, 0, "Indirect tail");
					total += culled[i];
					lost = std::max(lost, double(std::abs(dense[i] - culled[i])) * (automatic ? .125 / 4096 : 1));
				}
				std::printf("Optics culling %s core %u tail %zu of %u energy %.12g omitted peak %.12g\n",
					name.c_str(), cores, active.size(), count, total, lost);
				if (lost > 1e-5 || (!automatic && (power > 0) != (total > 0)))
					throw std::runtime_error("Diffraction tail energy or culling tolerance failed");
			};
			run("direct", false, false, .02f);
			run("mapped", true, false, .02f);
			run("dim", true, true, .02f);
			run("off", true, false, 0);

			// A 64-fold magnification projects sigma to (48.5, 32.5) pixels.
			// A single narrower band must disable packing for the entire field.
			lights[0] = { Pixel{ .25f / 4096, .125f / 4096, .0625f / 4096 }, Pixel{ .5f, .5f, vx, vx } };
			ctx->UpdateSubresource(sources.data.Get(), 0, nullptr, lights.data(), 0, 0);
			const auto broad = [&](bool mixed) {
				for (UINT c = 0; c < 3; ++c) {
					const float scale = mixed && c == 2 ? 32.f : 64.f;
					std::array<Pixel, 4> points{};
					for (UINT i = 0; i < 4; ++i)
						points[i] = { .5f + (float(i % 2) - .5f) / scale, .5f + (float(i / 2) - .5f) / 64, 1 };
					ctx->UpdateSubresource(map.texture.Get(), c, nullptr, points.data(), 2 * sizeof(Pixel), 0);
				}
				projectField(true, false, .02f);
				const auto output = projected.Read<Pixel>(commands);
				const auto args = dispatch.Read<UINT>(commands);
				Save(mixed ? "project-mixed" : "project-broad", output);
				Save(mixed ? "dispatch-mixed" : "dispatch-broad", args);
				for (UINT c = 0; c < 3; ++c) {
					const double scale = mixed && c == 2 ? .25 : .5;
					Expect(output[2 * c][3], 1, 0, "Broad projection");
					Expect(output[2 * c + 1][0], w * w * scale * scale, 0, "Magnified variance x");
					Expect(output[2 * c + 1][1], h * h * .25, 0, "Magnified variance y");
				}
				if (args[0] != (mixed ? count : (count + 3) / 4) || args[1] != (mixed ? 12u : 3u) ||
					args[2] != 1 || args[3] != count)
					throw std::runtime_error("Broad field dispatch did not follow its narrowest band");
				auto order = work.Read<UINT>(commands);
				std::sort(order.begin(), order.end());
				const auto tiles = masks.Read<UINT>(commands);
				for (UINT i = 0; i < count; ++i)
					if (order[i] != i || (tiles[i] & 0xffffu) != 1)
						throw std::runtime_error("Incomplete broad field tile coverage");
			};
			broad(true);
			broad(false);
			const auto batch = hardware ? scatter : commands.Compute(root, source, "BroadEmitter");
			std::printf("Optics broad field %s via %s\n", skyrim ? "Skyrim" : "FO4", hardware ? entry : "BroadEmitter");
			const auto packed = illuminate(batch.Get(), masks, work, dispatch);
			const auto separate = illuminate(scatter.Get(), masks, work,
				Storage(device, std::vector<UINT>{ count, 12, 1, count }, Storage::Kind::Dispatch));
			Save("rays-broad", packed);
			Save("separate-broad", separate);

			// The 8-pixel lattice lands on both final pixels, including the
			// clipped tile. Reconstruct from independent unbatched samples.
			static_assert((w - 1) % 8 == 0 && (h - 1) % 8 == 0 && count % 4 == 3);
			double peak = 0, sum = 0;
			for (UINT i = 0; i < packed.size(); ++i) {
				const UINT x = i % w, y = i / w % h, offset = i - x - w * y;
				const auto row = [&](UINT v) -> double {
					const UINT u = x / 8 * 8, base = offset + w * v;
					return std::lerp(double(separate[base + u]), double(separate[base + std::min(u + 8, w - 1)]), (x % 8) / 8.);
				};
				const UINT v = y / 8 * 8;
				const double expected = std::lerp(row(v), row(std::min(v + 8, h - 1)), (y % 8) / 8.);
				Expect(packed[i], expected, 1e-13 + 1e-6 * std::abs(expected), "Packed diffraction lattice");
				peak = std::max(peak, std::abs(packed[i] - expected));
				sum += packed[i];
			}
			if (sum <= 0)
				throw std::runtime_error("Empty broad field");
			std::printf("Optics broad field %u tiles %u groups energy %.12g lattice error %.12g\n",
				count, (count + 3) / 4, sum, peak);
		}

		// Normal incidence through a flat uncoated plate. The exit and entry
		// faces reflect once each, so the stop is crossed three times.
		void GlassPlate()
		{
			const auto flareFile = skyrim ? "PostProcessing/PhysicalLensFlare/flare.cs.hlsl" : "FO4/PostProcessing/PhysicalLensFlare/flare.cs.hlsl";
			constexpr auto planFile = "PostProcessing/PhysicalLensFlare/planning.cs.hlsl";
			constexpr auto beamFile = "PostProcessing/PhysicalLensFlare/beam.trace.cs.hlsl";
			const Defines layers{ { "PHYSICAL_LENS_AREA_LAYERS", "1" } }, planning{ { "PHYSICAL_LENS_PLANNING", "1" } };
			const auto pickJobs = commands.Compute(root, flareFile, "BuildJobs", layers);
			const auto request = commands.Compute(root, planFile, "RequestPlans");
			const auto bake = commands.Compute(root, planFile, "BakeRequestedPlans");
			const auto expand = commands.Compute(root, planFile, "ExpandCachedJobs");
			const auto traceBeams = commands.Compute(root, beamFile, "TraceBeams", planning);
			const auto shade = commands.Compute(root, beamFile, "ShadeBeams", layers);
			const auto reduce = commands.Compute(root, flareFile, "ReduceGhosts", planning);

			glass::Model model{};
			model.count = 3;
			model.sensorZ = model.focalLength = 50;
			model.pupilRadius = 4;
			model.interfaces[0] = { 0, 0, 16, 0, 1, 0, 1.5f, 0 };
			model.interfaces[1] = { 3, 0, 4, 1, 1.5f, 0, 1.5f, 0 };
			model.interfaces[2] = { 6, 0, 16, 0, 1.5f, 0, 1, 0 };
			const auto path = glass::BuildPath(model, 2, 0, 0);
			constexpr double power = .04 * .04 * .96 * .96;
			Expect(path.sensorMap[2], power, 1e-9, "Plate Fresnel transmission");
			glass::Parameters p{};
			p.width = w;
			p.height = h;
			p.outputWidth = hw;
			p.outputHeight = hh;
			p.surfaceCount = model.count;
			p.surfaces = model.interfaces;
			p.sensorWidth = 36;
			p.sensorHeight = 24;
			p.sensorZ = model.sensorZ;
			p.focalLength = model.focalLength;
			p.pupilRadius = model.pupilRadius;
			p.fNumber = 6.25f;
			p.coating = 0;
			p.blades = 8;
			p.pathCount = p.maxSources = 1;
			p.beamState = p.reserved = 1;
			commands.Constants(0, p);

			struct Job
			{
				Pixel bounds;
				UINT source, path;
				float weight, grid;
			};
			static_assert(sizeof(Job) == 32);
			auto* device = commands.device;
			Record light{ .25f, .125f, .0625f, 0, .5f, .5f, 0, 0 };
			const Storage sources(device, std::vector<Record>{ light });
			const Storage paths(device, std::vector<glass::GhostPath>{ path });
			const Storage jobs(device, std::vector<Job>(glass::PathsPerSource + 1));
			constexpr UINT vertices = glass::BeamDrawVertices;
			const std::vector<UINT> initial{ (glass::Vertices + 63) / 64, 0, 3, vertices, 0, 0, 0, 0, 1, 0, 1, 0, 1, 0, 3, 0,
				vertices, 0, 0, 0, 0, vertices, 0, 0, 0, 0, vertices, 0, 0, 0, 0, 0 };
			const Storage indirect(device, initial, Storage::Kind::Dispatch);
			auto* source = sources.srv.Get();
			auto* route = paths.srv.Get();
			auto* args = indirect.data.Get();
			Execute(pickJobs.Get(), { nullptr, source, route }, { nullptr, nullptr, jobs.uav.Get(), indirect.uav.Get() });
			const auto counts = indirect.Read<UINT>(commands);
			if (counts[1] != 1 || counts[4] != 1 || counts[9] != 1 || counts[13] != 1 || counts[17] || counts[22] || counts[27])
				throw std::runtime_error("Point source did not request one reflected beam");

			const Storage status(device, std::vector<UINT>(65)), requests(device, std::vector<UINT>(4));
			const Storage plans(device, std::vector<Pixel>(65 * 6)), pupil(device, std::vector<Pair>(glass::Grid));
			const auto anchors = [&](UINT expected) {
				const Storage fresh(device, std::vector<UINT>{ 0, 1, 1, 0 }, Storage::Kind::Dispatch);
				Execute(request.Get(), { nullptr, source, route, jobs.srv.Get() },
					{ status.uav.Get(), nullptr, nullptr, fresh.uav.Get(), requests.uav.Get() }, args, 32);
				if (fresh.Read<UINT>(commands)[0] != expected)
					throw std::runtime_error("Unexpected pupil cache miss count");
				if (expected) {
					auto entries = requests.Read<UINT>(commands);
					entries.resize(expected);
					std::sort(entries.begin(), entries.end());
					if (entries != std::vector<UINT>{ 0, 1, 2 })
						throw std::runtime_error("Wrong incidence anchors for the optical axis");
					Execute(bake.Get(), { requests.srv.Get(), source, route },
						{ nullptr, nullptr, nullptr, nullptr, nullptr, plans.uav.Get() }, fresh.data.Get());
				}
			};
			anchors(3);
			anchors(0);
			const auto expandGrid = [&] {
				Execute(expand.Get(), { nullptr, source, route, nullptr, nullptr, nullptr, plans.srv.Get() },
					{ nullptr, nullptr, jobs.uav.Get(), nullptr, pupil.uav.Get() }, args, 32);
			};
			expandGrid();
			const auto job = jobs.Read<Job>(commands).front();
			if (!std::isfinite(job.grid) || job.grid < 17 || job.grid > glass::Grid)
				throw std::runtime_error("Plate grid outside the pupil buffer");
			const auto grid = UINT(job.grid);
			if (job.source || job.path || job.weight != 1 || job.grid != float(grid) || !(grid & 1))
				throw std::runtime_error("Invalid plate grid or source");
			auto table = plans.Read<Pixel>(commands);
			table.resize(3 * 6);
			Save("plate-plans", table);
			auto samples = pupil.Read<Pair>(commands);
			samples.resize(grid);
			Save("plate-pupil", samples);

			constexpr UINT plane = glass::PathsPerSource * 3 * glass::Vertices;
			const Storage rays(device, std::vector<Pixel>(6 * plane)), bundles(device, std::vector<Record>(3));
			const std::array<ID3D11ShaderResourceView*, 7> input{ nullptr, source, route, jobs.srv.Get(), pupil.srv.Get() };
			const auto traceGrid = [&] {
				Execute(traceBeams.Get(), input, { nullptr, rays.uav.Get() }, args);
				Execute(shade.Get(), input, { nullptr, rays.uav.Get() }, args);
				Execute(reduce.Get(), { rays.srv.Get(), source, route, jobs.srv.Get(), pupil.srv.Get() },
					{ nullptr, nullptr, nullptr, nullptr, bundles.uav.Get() }, args, 48);
			};
			traceGrid();
			const auto nodes = rays.Read<Pixel>(commands);
			const auto moments = bundles.Read<Record>(commands);
			Save("plate-bundles", moments);
			std::vector<Pixel> active;
			active.reserve(6 * 3 * grid * grid);
			for (UINT c = 0; c < 3; ++c) {
				const double raw = power * path.spectrum[c][2];
				const double density = raw * p.sensorWidth * p.sensorHeight / (std::numbers::pi * 16);
				double flux = 0, areaSum = 0;
				std::array<double, 2> mean{};
				for (UINT i = 0; i < grid * grid; ++i) {
					const UINT k = c * glass::Vertices + i;
					for (UINT layer = 0; layer < 6; ++layer)
						active.push_back(nodes[k + layer * plane]);
					const auto& ray = nodes[k];
					const auto& stop = nodes[k + plane];
					const auto& aperture = nodes[k + 2 * plane];
					const auto& shadeNode = nodes[k + 3 * plane];
					const double x = aperture[2], y = aperture[3];
					Expect(x, std::lerp(job.bounds[0], job.bounds[2], samples[i % grid][0]), 2e-6, "Plate pupil X");
					Expect(y, std::lerp(job.bounds[1], job.bounds[3], samples[i / grid][1]), 2e-6, "Plate pupil Y");
					Expect(aperture[0], raw, 1e-8, "Two reflected and two transmitted rays");
					Expect(ray[0], -2 * x / p.sensorWidth, 1e-6, "Plate sensor X");
					Expect(ray[1], 2 * y / p.sensorHeight, 1e-6, "Plate sensor Y");
					Expect(stop[0], x / 4, 1e-6, "Plate stop X");
					Expect(stop[1], y / 4, 1e-6, "Plate stop Y");
					Expect(stop[2], 1 - std::hypot(x, y) / 16, 1e-6, "Glass clearance");
					const double radial = std::max({ std::abs(x), std::abs(y), (std::abs(x) + std::abs(y)) / std::numbers::sqrt2 });
					const double clearance = 1 - radial / (4 * std::cos(std::numbers::pi / 8));
					Expect(stop[3], clearance, 2e-5, "Octagonal stop");
					Expect(ray[3], clearance, 2e-5, "Limiting aperture");
					for (UINT crossing : { 4u, 5u }) {
						const auto& extra = nodes[k + crossing * plane];
						if (extra != Pixel{ stop[0], stop[1], stop[3], 1 })
							throw std::runtime_error("Missing second or third plate stop");
					}
					Expect(shadeNode[0], density, 2e-6, "Uniform plate beam density");
					Expect(shadeNode[1], 0, 1e-6, "Achromatic plate X");
					Expect(shadeNode[2], 0, 1e-6, "Achromatic plate Y");
					areaSum += aperture[1];
					flux += ray[2];
					for (UINT axis = 0; axis < 2; ++axis)
						mean[axis] += ray[axis] * ray[2];
				}
				Expect(areaSum, (job.bounds[2] - job.bounds[0]) * (job.bounds[3] - job.bounds[1]), 1e-4, "Pupil area");
				const auto& bundle = moments[c];
				Expect(bundle[2], flux, 1e-8, "Integrated beam flux");
				if (flux <= 0 || flux >= raw || bundle[3] != 1)
					throw std::runtime_error("Missing or unclipped plate beam");
				for (UINT axis = 0; axis < 2; ++axis)
					Expect(bundle[axis], mean[axis] / flux, 1e-6, "Beam centroid");
				std::printf("Optics plate band %u grid %u raw %.12g flux %.12g coverage %.9g\n", c, grid, raw, flux, flux / raw);
			}
			Save("plate-rays", active);

			const auto prepare = [&](float sigma) {
				const float scale = sigma * p.focalLength / path.sensorMap[1];
				const float dx = scale / p.outputWidth, dy = scale / p.outputHeight;
				light[6] = dx * dx;
				light[7] = dy * dy;
				auto* ctx = commands.context;
				ctx->UpdateSubresource(sources.data.Get(), 0, nullptr, light.data(), 0, 0);
				ctx->UpdateSubresource(args, 0, nullptr, initial.data(), 0, 0);
				commands.Constants(0, p);
				Execute(pickJobs.Get(), { nullptr, source, route }, { nullptr, nullptr, jobs.uav.Get(), indirect.uav.Get() });
				if (!sigma)
					ctx->ClearUnorderedAccessViewUint(status.uav.Get(), std::array<UINT, 4>{}.data());
				anchors(sigma ? 0 : 3);
				expandGrid();
				traceGrid();
			};
			RasterPlate(p, path, light, indirect, bundles, { rays.srv.Get(), source, route, jobs.srv.Get(), bundles.srv.Get() }, prepare);
		}

		void RasterPlate(glass::Parameters& p, const glass::GhostPath& path, const Record& light, const Storage& indirect,
			const Storage& bundles, std::array<ID3D11ShaderResourceView*, 6> views, const auto& prepare)
		{
			constexpr auto file = "PostProcessing/PhysicalLensFlare/beam.hlsl";
			const auto slot = skyrim ? 5u : 1u;
			auto* device = commands.device;
			// Skyrim binds the band at b5. FO4 reserves b5 for game data.
			const auto code = [&](const char* name, bool vertex = false) {
				Defines options;
				if (vertex)
					options.emplace_back("PHYSICAL_LENS_AREA_LAYERS", "1");
				if (!skyrim)
					options.emplace_back("b5", "b1");
				const auto blob = skyrim ? SkyrimCode(root, file, name, vertex, options) :
				                           Passes::Code(root, file, vertex ? "vs_5_0" : "ps_5_0", name, options);
				ComPtr<ID3D11ShaderReflection> reflection;
				Verify(D3DReflect(blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&reflection)));
				D3D11_SHADER_INPUT_BIND_DESC binding{};
				Verify(reflection->GetResourceBindingDescByName("GhostChannel", &binding));
				if (binding.Type != D3D_SIT_CBUFFER || binding.BindPoint != slot)
					throw std::runtime_error(std::string(name) + " used the wrong ghost channel slot");
				return blob;
			};
			const auto vertex = code("VSMain", true);
			ComPtr<ID3D11VertexShader> vs;
			Verify(device->CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, &vs));
			const auto pixel = [&](const char* entry) {
				const auto ps = code(entry);
				ComPtr<ID3D11PixelShader> shader;
				Verify(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &shader));
				return shader;
			};
			const auto normal = pixel("PSMain"), violet = pixel("PSPackedViolet"), coarse = pixel("PSArea");
			const auto indices = glass::BeamIndices();
			const D3D11_BUFFER_DESC desc{ sizeof(indices), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER };
			const D3D11_SUBRESOURCE_DATA init{ indices.data() };
			ComPtr<ID3D11Buffer> index;
			Verify(device->CreateBuffer(&desc, &init, &index));
			D3D11_BLEND_DESC blend{};
			auto& target = blend.RenderTarget[0];
			target.BlendEnable = TRUE;
			target.SrcBlend = target.DestBlend = target.SrcBlendAlpha = target.DestBlendAlpha = D3D11_BLEND_ONE;
			target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			ComPtr<ID3D11BlendState> additive;
			Verify(device->CreateBlendState(&blend, &additive));
			D3D11_RASTERIZER_DESC raster{};
			raster.FillMode = D3D11_FILL_SOLID;
			raster.CullMode = D3D11_CULL_NONE;
			raster.DepthClipEnable = TRUE;
			ComPtr<ID3D11RasterizerState> twoSided;
			Verify(device->CreateRasterizerState(&raster, &twoSided));

			// All four resolutions have a pixel centre exactly on the optical axis.
			constexpr UINT width = 597, height = 341, size = width * height;
			constexpr UINT nx = (width + 7) / 8, ny = (height + 7) / 8;
			p.width = 2 * width - 1;
			p.height = 2 * height - 1;
			p.outputWidth = width;
			p.outputHeight = height;
			const Bands fine(device, width, height, DXGI_FORMAT_R32_FLOAT, 1, D3D11_BIND_RENDER_TARGET);
			ComPtr<ID3D11RenderTargetView> channels[2];
			for (UINT c = 0; c < 2; ++c) {
				D3D11_RENDER_TARGET_VIEW_DESC slice{};
				slice.Format = DXGI_FORMAT_R32_FLOAT;
				slice.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
				slice.Texture2DArray = { 0, c, 1 };
				Verify(device->CreateRenderTargetView(fine.texture.Get(), &slice, &channels[c]));
			}
			const Surface blue(device, width, height, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_RENDER_TARGET);
			const Surface red(device, width, height, DXGI_FORMAT_R32_FLOAT, 0);
			const auto layer = [&](UINT div) { return Surface(device, width / div + 8, height / div + 8, rgba, D3D11_BIND_RENDER_TARGET); };
			const Surface broad[]{ layer(4), layer(16), layer(64) };
			const Storage tiles(device, std::vector<UINT>(nx * ny, 0x10001u));
			// Known spectral transmission tests the PS slot independently of the VS.
			const std::vector<Pixel> spectral(16 * 16, Pixel{ .75f, .5f, .25f, 1 });
			const D3D11_SUBRESOURCE_DATA data{ spectral.data(), 16 * sizeof(Pixel) };
			const Surface field(device, 16, 16, rgba, 0, &data);
			ComPtr<ID3D11DeviceContext> ctx;
			Verify(device->CreateDeferredContext(0, &ctx));
			const auto bind = [&](UINT reg, UINT channel, UINT level) {
				const UINT values[]{ channel, level, 0, 0 };
				const D3D11_BUFFER_DESC cb{ sizeof(values), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
				const D3D11_SUBRESOURCE_DATA source{ values };
				ComPtr<ID3D11Buffer> band;
				Verify(device->CreateBuffer(&cb, &source, &band));
				ctx->VSSetConstantBuffers(reg, 1, band.GetAddressOf());
				ctx->PSSetConstantBuffers(reg, 1, band.GetAddressOf());
			};

			Triple control{};
			const auto run = [&](std::string name, float sigma, UINT mask, UINT level, bool cached = false) {
				p.ghostDiffraction = sigma ? 0.f : .5f;
				prepare(sigma);
				const auto counts = indirect.Read<UINT>(commands);
				if (counts[4] != 1 || counts[17] != (mask & 1) || counts[22] != (mask >> 1 & 1) || counts[27] != (mask >> 2 & 1))
					throw std::runtime_error("Unexpected area dispatch for " + name);
				ComPtr<ID3D11Buffer> params;
				commands.context->CSGetConstantBuffers(0, 1, &params);
				ctx->VSSetConstantBuffers(0, 1, params.GetAddressOf());
				ctx->PSSetConstantBuffers(0, 1, params.GetAddressOf());
				ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
				ctx->IASetIndexBuffer(index.Get(), DXGI_FORMAT_R16_UINT, 0);
				ctx->VSSetShader(vs.Get(), nullptr, 0);
				views[5] = cached ? ghostAtlas.Get() : field.srv.Get();
				ctx->VSSetShaderResources(0, 6, views.data());
				ctx->PSSetShaderResources(5, 1, &views[5]);
				ctx->PSSetSamplers(0, 1, border.GetAddressOf());
				ctx->VSSetSamplers(0, 1, border.GetAddressOf());
				ctx->OMSetBlendState(additive.Get(), nullptr, ~0u);
				ctx->RSSetState(twoSided.Get());
				const auto output = [&](ID3D11RenderTargetView* rtv, UINT x, UINT y) {
					const D3D11_VIEWPORT viewport{ 0, 0, float(x), float(y), 0, 1 };
					ctx->ClearRenderTargetView(rtv, Pixel{}.data());
					ctx->RSSetViewports(1, &viewport);
					ctx->OMSetRenderTargets(1, &rtv, nullptr);
				};
				const auto draw = [&](UINT c, UINT pass, UINT offset) {
					bind(6 - slot, (c + 1) % 3, (pass + 1) % 4);  // Wrong but valid band in the unused slot.
					bind(slot, c, pass);
					ctx->DrawIndexedInstancedIndirect(indirect.data.Get(), offset);
				};
				for (UINT c = 0; c < 3; ++c) {
					output(c == 2 ? blue.rtv.Get() : channels[c].Get(), width, height);
					ctx->PSSetShader(c == 2 ? violet.Get() : normal.Get(), nullptr, 0);
					draw(c, 0, 12);
				}
				ctx->PSSetShader(coarse.Get(), nullptr, 0);
				for (UINT i = 0; i < 3; ++i) {
					output(broad[i].rtv.Get(), broad[i].width, broad[i].height);
					for (UINT c = 0; c < 3; ++c)
						draw(c, i + 1, 64 + 20 * i);
				}
				ctx->OMSetRenderTargets(0, nullptr, nullptr);
				ctx->CopySubresourceRegion(red.texture.Get(), 0, 0, 0, 0, fine.texture.Get(), 0, nullptr);
				ID3D11ShaderResourceView* inputs[]{ indirect.srv.Get(), blue.srv.Get(), broad[0].srv.Get(), broad[1].srv.Get(), broad[2].srv.Get() };
				ID3D11UnorderedAccessView* outputs[]{ fine.uav.Get(), tiles.uav.Get() };
				ctx->CSSetShaderResources(0, 5, inputs);
				ctx->CSSetSamplers(0, 1, border.GetAddressOf());
				ctx->CSSetUnorderedAccessViews(0, 2, outputs, nullptr);
				ctx->CSSetShader(area.Get(), nullptr, 0);
				ctx->Dispatch(nx, ny, 1);
				ComPtr<ID3D11CommandList> list;
				Verify(ctx->FinishCommandList(FALSE, &list));
				commands.context->ExecuteCommandList(list.Get(), TRUE);

				const auto image = fine.Read<float>(commands);
				const auto direct = red.Read<float>(commands.context);
				const auto shortWave = blue.Read<Pair>(commands.context);
				Save("beam-" + name, image);
				std::vector<UINT> occupied(nx * ny, 0x10001u);
				Triple sum{};
				for (UINT i = 0; i < size; ++i) {
					for (UINT c = 0; c < 3; ++c) {
						const float value = image[c * size + i];
						if (value < 0)
							throw std::runtime_error("Negative beam energy");
						sum[c] += value;
						if (value > 0)
							occupied[i % width / 8 + i / width / 8 * nx] |= 0x20000u;
					}
					if (!level) {
						Expect(image[i], direct[i] + shortWave[i][1], 0, "Violet contribution to red");
						Expect(image[2 * size + i], shortWave[i][0], 0, "Packed blue");
						Expect(shortWave[i][1], shortWave[i][0] * path.spectrum[0][3], 1e-8, "Violet response");
					} else if (direct[i] || shortWave[i] != Pair{})
						throw std::runtime_error("Broad beam leaked into the fine target");
				}
				if (tiles.Read<UINT>(commands) != occupied || *std::min_element(sum.begin(), sum.end()) <= 0)
					throw std::runtime_error("Missing beam or wrong occupancy mask for " + name);
				const auto centre = size / 2;
				if (cached) {
					std::printf("Optics ghost beam sum %.9g %.9g %.9g centre %.9g %.9g %.9g\n",
						sum[0], sum[1], sum[2], image[centre], image[size + centre], image[2 * size + centre]);
					for (UINT c = 0; c < 3; ++c)
						if (sum[c] == control[c] || image[c * size + centre] <= 0)
							throw std::runtime_error("Ghost diffraction cache did not affect the beam");
					return;
				}
				if (!level)
					control = sum;
				std::printf("Optics beam %s b%u sigma %.0f mask %u sum %.9g %.9g %.9g centre %.9g %.9g %.9g\n",
					name.c_str(), slot, sigma, mask, sum[0], sum[1], sum[2], image[centre], image[size + centre], image[2 * size + centre]);
				if (!level) {
					Save("beam-packed", shortWave);
					const float axis[]{ direct[centre], image[size + centre], shortWave[centre][0] };
					for (UINT c = 0; c < 3; ++c) {
						const double power = path.sensorMap[2] * path.spectrum[c][2] * light[c];
						const double gain = .5 + .5 * spectral[0][c];
						Expect(axis[c], power * 36 * 24 / (16 * std::numbers::pi) * gain, 2e-6, "On-axis reflected density");
					}
				} else {
					const auto raw = broad[level - 1].Read<Pixel>(commands.context);
					Save("area-" + name, raw);
					const auto& axis = raw[raw.size() / 2];
					for (UINT c = 0; c < 3; ++c)
						Expect(image[c * size + centre], axis[c], 1e-8, "Centred cubic reconstruction");
					if (level > 1) {
						// The broadest sources use a single normalised, truncated
						// Gaussian. Evaluate its continuous value at the optical axis.
						const auto moments = bundles.Read<Record>(commands);
						Triple expected{};
						for (UINT c = 0; c < 3; ++c) {
							const auto& m = moments[c];
							Expect(m[7], 1, 0, "Full moment weight");
							const double x = m[0] * width * .5, y = m[1] * height * .5;
							const double det = double(m[4]) * m[5] - double(m[6]) * m[6];
							const double r2 = (m[5] * x * x + m[4] * y * y - 2 * m[6] * x * y) / det;
							const double scale = (std::exp(-.5 * r2) - std::exp(-4.5)) / (1 - 5.5 * std::exp(-4.5));
							expected[c] = light[c] * m[2] * m[3] * size * scale / (2 * std::numbers::pi * std::sqrt(det));
						}
						expected[0] += path.spectrum[0][3] * expected[2];
						for (UINT c = 0; c < 3; ++c)
							Expect(axis[c], expected[c], 2e-5 * expected[c], "On-axis broad beam");
					}
				}
			};
			run("fine", 0, 0, 0);
			if (ghostAtlas)
				run("ghost", 0, 0, 0, true);
			run("quarter", 4, 1, 1);
			// The job requests both layers at sigma 64. Its integrated moment
			// selects the second and suppresses the per-cell copy in the third.
			run("middle", 64, 6, 2);
			run("outer", 130, 4, 3);
		}

		// Use the shipping 512-point transform. The shared bake borrows
		// scratch 0 and 2, leaving the direct-light spectrum in texture 1.
		ComPtr<ID3D11ShaderResourceView> GhostAtlas(const Bands& first, const Bands& second, const Bands& direct,
			const std::vector<Pixel>& before)
		{
			constexpr UINT n = ghostWave::Size;
			static_assert(n == 512 && n == PhysicalLensAperture::Size);
			constexpr auto file = "PostProcessing/PhysicalLensFlare/ghost_wave.cs.hlsl";
			auto* device = commands.device;
			auto* ctx = commands.context;
			UINT format = 0;
			Verify(device->CheckFormatSupport(rgba, &format));
			D3D11_FEATURE_DATA_FORMAT_SUPPORT2 typed{ rgba };
			const bool queried = SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, &typed, sizeof(typed)));
			std::printf("Optics ghost format %s mips %u typed load %u store %u queried %u\n", skyrim ? "Skyrim" : "FO4",
				UINT(bool(format & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)), UINT(bool(typed.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD)),
				UINT(bool(typed.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE)), UINT(queried));
			const auto materialCS = commands.Compute(root, file, "BuildMaterial");
			const auto fieldCS = commands.Compute(root, file, "BuildField");
			const auto fftCS = commands.Compute(root, file, "Transform");
			const auto sumCS = commands.Compute(root, file, "Accumulate");
			const Surface material(device, n, n, rgba, D3D11_BIND_UNORDERED_ACCESS);
			const D3D11_TEXTURE2D_DESC description{ n, n, 0, 1, rgba, { 1, 0 }, D3D11_USAGE_DEFAULT,
				D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS };
			ComPtr<ID3D11Texture2D> atlas;
			ComPtr<ID3D11ShaderResourceView> srv;
			ComPtr<ID3D11UnorderedAccessView> uav;
			Verify(device->CreateTexture2D(&description, nullptr, &atlas));
			Verify(device->CreateShaderResourceView(atlas.Get(), nullptr, &srv));
			Verify(device->CreateUnorderedAccessView(atlas.Get(), nullptr, &uav));
			D3D11_TEXTURE2D_DESC actual{};
			atlas->GetDesc(&actual);
			if (actual.MipLevels != 10)
				throw std::runtime_error("Missing ghost mip levels");
			const D3D11_BUFFER_DESC desc{ sizeof(ghostWave::Parameters), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
			ComPtr<ID3D11Buffer> buffer;
			Verify(device->CreateBuffer(&desc, nullptr, &buffer));
			ComPtr<ID3D11DeviceContext> deferred;
			if (!skyrim)
				Verify(device->CreateDeferredContext(0, &deferred));

			const auto previous = [&](ID3D11DeviceContext* context) {
				context->PSSetShaderResources(5, 1, srv.GetAddressOf());
				context->VSSetShaderResources(5, 1, srv.GetAddressOf());
				context->CSSetShaderResources(0, 1, first.srv.GetAddressOf());
				context->CSSetUnorderedAccessViews(0, 1, second.uav.GetAddressOf(), nullptr);
			};
			const auto bake = [&](ID3D11DeviceContext* context, const ghostWave::Parameters& params) {
				context->OMSetRenderTargets(0, nullptr, nullptr);
				ID3D11ShaderResourceView* empty[6]{};
				context->PSSetShaderResources(0, 6, empty);
				context->VSSetShaderResources(0, 6, empty);
				ghostWave::Bake(context, { materialCS.Get(), fieldCS.Get(), fftCS.Get(), sumCS.Get() },
					buffer.Get(), params, { first.srv.Get(), second.srv.Get() }, { first.uav.Get(), second.uav.Get() },
					material.srv.Get(), material.uav.Get(), srv.Get(), uav.Get());
			};
			const auto restore = [&](const ghostWave::Parameters& params) {
				ComPtr<ID3D11Buffer> oldCB, newCB;
				ctx->CSGetConstantBuffers(1, 1, &oldCB);
				previous(ctx);
				if (skyrim) {
					PhysicalLensInternal::OpticalBindings bindings(ctx);
					bake(ctx, params);
					// RasterPass restores pixel resources in the game.
					ctx->PSSetShaderResources(5, 1, srv.GetAddressOf());
				} else {
					previous(deferred.Get());
					bake(deferred.Get(), params);
					ComPtr<ID3D11CommandList> list;
					Verify(deferred->FinishCommandList(FALSE, &list));
					ctx->ExecuteCommandList(list.Get(), TRUE);
				}
				ComPtr<ID3D11ShaderResourceView> ps, vs, cs;
				ComPtr<ID3D11UnorderedAccessView> output;
				ctx->PSGetShaderResources(5, 1, &ps);
				ctx->VSGetShaderResources(5, 1, &vs);
				ctx->CSGetShaderResources(0, 1, &cs);
				ctx->CSGetUnorderedAccessViews(0, 1, &output);
				ctx->CSGetConstantBuffers(1, 1, &newCB);
				if (ps.Get() != srv.Get() || vs.Get() != srv.Get() || cs.Get() != first.srv.Get() ||
					output.Get() != second.uav.Get() || oldCB.Get() != newCB.Get())
					throw std::runtime_error("Ghost bake lost a prior resource binding");
				ID3D11ShaderResourceView* empty = nullptr;
				ID3D11UnorderedAccessView* unused = nullptr;
				ctx->VSSetShaderResources(5, 1, &empty);
				ctx->PSSetShaderResources(5, 1, &empty);
				ctx->CSSetShaderResources(0, 1, &empty);
				ctx->CSSetUnorderedAccessViews(0, 1, &unused, nullptr);
			};

			const auto run = [&](std::string name, const ghostWave::Parameters& params) {
				restore(params);
				const auto pupil = material.Read<Pixel>(ctx);
				double energy = 0, clear = 0;
				for (const auto& pixel : pupil) {
					if (pixel[0] < 0 || pixel[0] > 1 || std::floor(pixel[0] * 16) != pixel[0] * 16 ||
						pixel[1] < 0 || pixel[3] || (!params.surface[0] && (pixel[1] || pixel[2])))
						throw std::runtime_error("Invalid ghost aperture coverage or attenuation");
					const double intensity = double(pixel[0]) * pixel[0];
					clear += intensity;
					energy += intensity * std::exp(-2. * params.surface[0] * pixel[1]);
				}
				if (!(energy > 0) || (params.surface[0] && energy >= clear))
					throw std::runtime_error("Missing pupil transmission or surface loss");

				std::vector<Pixel> levels;
				levels.reserve((4 * n * n - 1) / 3);
				Triple flux{};
				double peak = 0;
				UINT previousOffset = 0;
				for (UINT mip = 0; mip < actual.MipLevels; ++mip) {
					const UINT side = n >> mip;
					const Surface slice(device, side, side, rgba, 0);
					ctx->CopySubresourceRegion(slice.texture.Get(), 0, 0, 0, 0, atlas.Get(), mip, nullptr);
					const auto current = slice.Read<Pixel>(ctx);
					for (UINT i = 0; i < current.size(); ++i) {
						const auto& pixel = current[i];
						if (pixel[3] || *std::min_element(pixel.begin(), pixel.end()) < 0)
							throw std::runtime_error("Invalid ghost field intensity");
						for (UINT c = 0; c < 3; ++c) {
							if (mip == 0) {
								flux[c] += pixel[c];
								continue;
							}
							const UINT pitch = 2 * side, base = previousOffset + (i / side) * 2 * pitch + 2 * (i % side);
							const double mean = .25 * (double(levels[base][c]) + levels[base + 1][c] +
														  levels[base + pitch][c] + levels[base + pitch + 1][c]);
							peak = std::max(peak, std::abs(pixel[c] - mean));
							Expect(pixel[c], mean, 2e-6, "Ghost mip average");
						}
					}
					previousOffset = UINT(levels.size());
					levels.insert(levels.end(), current.begin(), current.end());
				}
				std::printf("Optics ghost %s energy %.12g clear %.12g RGB %.12g %.12g %.12g mip error %.9g\n",
					name.c_str(), energy, clear, flux[0], flux[1], flux[2], peak);
				for (double result : flux)
					Expect(result, energy, 1e-5 * energy, "Fractional Fourier energy");
				if (name != "restored") {
					Save("material-" + name, pupil);
					Save("atlas-" + name, levels);
				}
				return levels;
			};

			// Poison the first destination. Stage 0 must replace every texel.
			ctx->ClearUnorderedAccessViewFloat(uav.Get(), Pixel{ 10, 20, 30, 40 }.data());
			const ghostWave::Parameters plate{ { 8, 0, 0, 6.25f }, { 0, 4, 1, 0 } };
			const auto clean = run("plate", plate);
			if (!skyrim) {
				const auto cpu = PhysicalLensAperture::NearField({ 8, 0, 0, 6.25, 0, 4, 1 });
				double square = 0, maximum = 0;
				for (size_t i = 0; i < cpu.size(); ++i)
					for (UINT c = 0; c < 3; ++c) {
						const double error = std::abs(double(cpu[i][c]) - clean[i][c]);
						square += error * error;
						maximum = std::max(maximum, error);
					}
				const double rms = std::sqrt(square / (3 * cpu.size()));
				std::printf("Optics ghost CPU RMS %.12g maximum %.12g\n", rms, maximum);
				Expect(rms, 0, 1e-4, "Ghost CPU fractional Fourier RMS");
			}
			lens::Model model;
			double focal = 0;
			if (!lens::Configure(0, 5.6, .5, lens::Infinity, model, focal))
				throw std::runtime_error("Ghost prime prescription failed");
			const ghostWave::Parameters prime{
				{ float(glass::ApertureBladeCount(0)), float(model.minimumFNumber) / 5.6f, .2f, 5.6f },
				{ .25f, float(model.focalLength / (2 * 5.6f)), 1, 0 }
			};
			const auto native = run("prime", prime);
			if (!lens::ConfigureCamera(glass::PresetCount, 35, 4, 2000, 6, .65f, model, focal))
				throw std::runtime_error("Ghost linked zoom prescription failed");
			const ghostWave::Parameters linked{ { 6, -1.f - .65f, .4f, 4 },
				{ .25f, float(35. / 8 * lens::CameraApertureExtent(6, .65f)), float(glass::PresetCount + 1), 0 } };
			const auto zoom = run("linked", linked);
			if (clean == native || native == zoom || zoom == clean || run("restored", plate) != clean)
				throw std::runtime_error("Ghost cache did not follow the changed prescription");
			if (direct.Read<Pixel>(commands) != before)
				throw std::runtime_error("Ghost bake overwrote the direct-source spectrum");
			return srv;
		}

		// The spectral filter integrates 69 wavelengths per output pixel.
		// Keep the larger cache test optional on the software device.
		void Spectrum(const Bands& pupil, const Bands& scratch)
		{
			constexpr UINT size = 512;
			constexpr auto mainFile = "PostProcessing/PhysicalLensImaging/diffraction.cs.hlsl";
			const auto filter = commands.Compute(root, "PostProcessing/PhysicalLensImaging/diffraction_amplitude.cs.hlsl",
				"FilterAmplitudeSpectrum");
			const auto prefix = commands.Compute(root, mainFile, "PrefixTail");
			const auto core = commands.Compute(root, mainFile, "BuildCoreKernel");
			lens::Model model;
			double projection{};
			if (!lens::Configure(0, 5.6, .5, lens::Infinity, model, projection))
				throw std::runtime_error("No spectral lens prescription");
			const auto table = lens::CameraTable(model, projection, 16. / 9);
			const auto params = lens::DiffractionTable(table, 1920, 1080, 5.6f, 10, .02f, size);
			commands.Constants(2, params);
			const Bands field(commands.device, size, size, rgba);
			const Storage kernel(commands.device, std::vector<Pixel>(12));
			Propagate(filter.Get(), pupil.srv.Get(), field.uav.Get(), 4, 64, 64, 3);
			const auto raw = field.Read<Pixel>(commands);
			Save("spectral-field", raw);
			Propagate(prefix.Get(), field.srv.Get(), scratch.uav.Get(), 3, size, 3, 1);
			Propagate(prefix.Get(), scratch.srv.Get(), field.uav.Get(), 3, size, 3, 1);
			Propagate(core.Get(), field.srv.Get(), kernel.uav.Get(), 5, 3, 1, 1);
			const auto atlas = field.Read<Pixel>(commands);
			const auto weights = kernel.Read<Pixel>(commands);
			Save("spectral-atlas", atlas);
			Save("spectral-core", weights);
			for (UINT c = 0; c < 3; ++c) {
				const float dx = params.sampling[c][0] * .5f, dy = params.sampling[c][1] * .5f;
				const auto overlap = [](UINT q, float step, double pixel) {
					const double centre = (double(q) - 256) * step;
					const auto hi = std::min(centre + .5 * step, pixel + .5);
					const auto lo = std::max(centre - .5 * step, pixel - .5);
					return std::max(hi - lo, 0.) / step;
				};
				double tailMass = 0, coreMass = 0;
				std::array<Triple, 3> centre{};
				for (UINT i = 0; i < size * size; ++i) {
					const UINT index = i + c * size * size;
					const auto& pixel = raw[index];
					if (pixel[0] < 0 || pixel[1] < 0 || pixel[2] < 0 || pixel[3] != 0 ||
						atlas[index][0] != pixel[0] || atlas[index][2] != pixel[2] || atlas[index][1] < pixel[1])
						throw std::runtime_error("Invalid spectral point spread");
					tailMass += pixel[1];
					const UINT x = i % size, y = i / size;
					if (std::abs(double(x) - 256) * dx > 1.5 + .5 * dx || std::abs(double(y) - 256) * dy > 1.5 + .5 * dy)
						continue;
					for (UINT v = 0; v < 3; ++v)
						for (UINT u = 0; u < 3; ++u) {
							const double mass = pixel[0] * overlap(x, dx, double(u) - 1) * overlap(y, dy, double(v) - 1);
							centre[v][u] += mass;
							coreMass += mass;
						}
				}
				if (coreMass <= 0 || tailMass <= 0)
					throw std::runtime_error("Missing spectral core or tail");
				const auto& energy = weights[4 * c + 3];
				Expect(energy[0], tailMass, 1e-6, "Integrated spectral tail");
				Expect(energy[1], coreMass, 1e-6, "Integrated spectral core");
				Expect(energy[2] * (tailMass + coreMass), 1, 1e-6, "Normalised spectral mass");
				for (UINT v = 0; v < 3; ++v)
					for (UINT u = 0; u < 3; ++u)
						Expect(weights[4 * c + v][u], centre[v][u] / coreMass, 1e-6, "Spectral convolution");
				std::printf("Optics spectrum band %u core %.12g tail %.12g scale %.12g\n", c, coreMass, tailMass, energy[2]);
			}
			ProjectSources(field, MaxDensity(field, atlas), kernel, params);
			if (OpticsOption(L"FO4CS_OPTICS_GHOST"))
				ghostAtlas = GhostAtlas(pupil, scratch, field, atlas);
		}

		// Reproduce the single-spectrum part of the detailed pupil cache.
		// The 512-sample aperture is zero-padded before both 1024 point FFTs.
		void Pupil()
		{
			constexpr UINT n = 1024, mid = n / 2;
			constexpr auto shader = "PostProcessing/PhysicalLensImaging/diffraction_detail.cs.hlsl";
			const auto build = commands.Compute(root, shader, "BuildDetailedPupil");
			const auto transform = commands.Compute(root, shader, "TransformDetailed");
			const auto normalize = commands.Compute(root, shader, "NormalizeDetailed");
			const auto prefix = commands.Compute(root, shader, "PrefixDetailed");
			lens::GPUParameters iris;
			iris.blades = 6;
			iris.rotation = .2f;
			iris.bladeCurvature = .4f;
			lens::DiffractionParameters wave;
			wave.pupilSize = 512;
			commands.Constants(0, iris);
			commands.Constants(2, wave);
			auto* ctx = commands.context;
			const Bands a(commands.device, n, n, rgba), b(commands.device, n, n, rgba);
			const auto readPlane = [&](const Bands& spectrum) {
				Surface sample(commands.device, n, n, rgba, 0);
				ctx->CopySubresourceRegion(sample.texture.Get(), 0, 0, 0, 0, spectrum.texture.Get(), 0, nullptr);
				return sample.Read<Pixel>(ctx);
			};

			Propagate(build.Get(), nullptr, a.uav.Get(), 2, n / 8, n / 8);
			double amplitude = 0, energy = 0;
			std::vector<float> values(n * n);
			{
				const auto pupil = readPlane(a);
				for (UINT i = 0; i < n * n; ++i) {
					const auto& pixel = pupil[i];
					const UINT x = i % n, y = i / n;
					if (pixel[0] < 0 || pixel[0] > 1 || pixel[1] != 0 || pixel[2] != 0 ||
						(pixel[0] && (x < 256 || x >= 768 || y < 256 || y >= 768)))
						throw std::runtime_error("Invalid padded pupil");
					Expect(pixel[3], pixel[0] * pixel[0], 0, "Pupil energy");
					amplitude += pixel[0];
					energy += pixel[3];
					values[i] = pixel[0];
				}
			}
			Save("pupil-coverage", values);
			// Each sector is an isosceles triangle and a parabolic cap.
			const double angle = std::numbers::pi / iris.blades;
			const double sag = (1 - std::cos(angle)) * iris.bladeCurvature;
			const double areaExpected = iris.blades * std::sin(angle) * (std::cos(angle) + 4 * sag / 3);
			const double areaMeasured = amplitude * std::pow(2.4 / wave.pupilSize, 2);
			// One half-diagonal of the 8x8 subpixel grid along the boundary.
			Expect(areaMeasured, areaExpected, .003, "Integrated pupil area");

			Propagate(transform.Get(), a.srv.Get(), b.uav.Get(), 3, n, 1);
			Propagate(transform.Get(), b.srv.Get(), a.uav.Get(), 3, n, 1);
			Propagate(normalize.Get(), a.srv.Get(), b.uav.Get(), 3, n / 8, n / 8);
			Propagate(prefix.Get(), b.srv.Get(), a.uav.Get(), 3, n, 1);
			Propagate(prefix.Get(), a.srv.Get(), b.uav.Get(), 3, n, 1);
			const auto spectrum = readPlane(b);
			std::array<double, 4> sectors{};
			double total = 0;
			for (UINT i = 0; i < n * n; ++i) {
				const auto& pixel = spectrum[i];
				if (pixel[0] < 0 || pixel[1] < pixel[0] || pixel[2] != 0 || pixel[3] != 0)
					throw std::runtime_error("Invalid pupil spectrum");
				total += pixel[0];
				sectors[2 * (i / n >= mid) + (i % n >= mid)] += pixel[0];
				values[i] = pixel[0];
			}
			Save("pupil-spectrum", values);
			for (UINT i = 0; i < n * n; ++i)
				values[i] = spectrum[i][1];
			Save("pupil-prefix", values);
			Expect(total, 1, 1e-5, "Parseval energy");
			const double dc = amplitude * amplitude / (energy * n * n);
			Expect(spectrum[mid * n + mid][0], dc, 1e-6, "Pupil DC");
			for (UINT i = 0; i < 4; ++i)
				Expect(spectrum[(mid - 1 + i / 2) * n + mid - 1 + i % 2][1], sectors[i], 1e-6, "Pupil quadrant");
			std::printf("Optics pupil area %.12g expected %.12g DC %.12g total %.12g\n", areaMeasured, areaExpected, dc, total);
			if (OpticsOption(L"FO4CS_OPTICS_SPECTRUM")) {
				Spectrum(b, a);
				GlassPlate();
			}
		}

		// Evaluate throughput on the optical axis with the independent double
		// precision Snell trace. Opposite rays have equal weight for six blades.
		static double CentreEnergy(const lens::Model& reversed, const lens::CameraTableParameters& table,
			const lens::GPUParameters& data, UINT band)
		{
			constexpr double wavelengths[]{ .65, .55, .45 };
			const auto& pupil = table.pupil[band];
			const UINT pairs = table.samples / 2;
			double total = 0;
			for (UINT i = 0; i < pairs; ++i) {
				const double angle = i * 2.399963229728653;
				const double radius = 1.2 * pupil[2] / pupil[1] * std::sqrt((i + .5) / pairs);
				const auto hit = lens::Trace(reversed, 0, 0, radius * std::cos(angle), radius * std::sin(angle),
					lens::Infinity, wavelengths[band], data.bladeCurvature < 0 ? 0u : data.blades, data.rotation, data.coating, data.bladeCurvature);
				const double scale = 1 + radius * radius;
				total += hit.transmission * 1.44 * pupil[3] / (scale * scale);
			}
			return total / pairs;
		}

		enum class Gate
		{
			Native,
			Full,
			Limited
		};

		std::vector<Pixel> Camera(const char* name, Bands& map, int preset, double fNumber, double focus, Gate gate = Gate::Native)
		{
			lens::Model model;
			double focal{};
			if (gate == Gate::Native) {
				if (!lens::Configure(preset, fNumber, .55, focus, model, focal))
					throw std::runtime_error("Could not configure optical model");
			} else {
				// A circular linked iris isolates the difference in film gate.
				// Skyrim uses the requested width, Fallout 4 also guards the
				// edge of the scaled image circle on wide camera projections.
				if (!lens::ConfigureCamera(preset, 24, fNumber, focus, 6, 1, model, focal))
					throw std::runtime_error("Could not configure linked camera");
				model.gateWidth = 36;
				model.gateHeight = 36.f / (float(w) / h);
				if (gate == Gate::Limited) {
					const auto widest = lens::Prime(preset, fNumber);
					const double scale = 24 / widest.focalLength;
					model.gateWidth = std::min(model.gateWidth, scale * widest.gateWidth);
					model.gateHeight = std::min(model.gateHeight, scale * widest.gateHeight);
				}
			}
			const auto reverse = lens::Reverse(model);
			auto data = lens::UploadParameters(reverse, 0, 6, .2f, 1.f);
			data.bladeCurvature = gate == Gate::Native ? float(model.minimumFNumber) / float(fNumber) : -2.f;
			const auto table = lens::CameraTable(model, focal, float(w) / h, focus);
			if (table.width != map.width || table.height != map.height)
				throw std::runtime_error("Camera table extent mismatch");
			commands.Constants(0, data);
			commands.Constants(1, table);
			auto* ctx = commands.context;
			ctx->CSSetUnorderedAccessViews(1, 1, map.uav.GetAddressOf(), nullptr);
			ctx->CSSetShader(trace.Get(), nullptr, 0);
			ctx->Dispatch(map.width, map.height, 3);
			ID3D11UnorderedAccessView* empty{};
			ctx->CSSetUnorderedAccessViews(1, 1, &empty, nullptr);
			const auto output = map.Read<Pixel>(commands);
			Save(name, output);
			const UINT size = map.width * map.height;
			for (UINT c = 0; c < 3; ++c) {
				const auto& centre = output[c * size + size / 2];
				Expect(centre[0], .5, 1e-5, "Lens optical axis X");
				Expect(centre[1], .5, 1e-5, "Lens optical axis Y");
				const auto expected = CentreEnergy(reverse, table, data, c);
				std::printf("Optics %s band %u GPU %.9g Snell %.9g\n", name, c, centre[2], expected);
				Expect(centre[2], expected, .0002, "Lens transmission");
				if (centre[2] <= 0)
					throw std::runtime_error("Lens optical axis occluded");
				for (UINT i = 0; i < size; ++i) {
					const auto& v = output[c * size + i];
					const UINT x = i % map.width, y = i / map.width;
					if (v[0] < 0 || v[0] > 1 || v[1] < 0 || v[1] > 1 || v[2] < 0 || v[3] != 0)
						throw std::runtime_error("Invalid camera map");
					if (!x || x == map.width - 1)
						Expect(v[0], x ? 1 : 0, 0, "Camera U at border");
					if (!y || y == map.height - 1)
						Expect(v[1], y ? 1 : 0, 0, "Camera V at border");
				}
			}
			return output;
		}

		void Ghosts(Bands& fine, const Storage& tiles)
		{
			// Resolve the red and blue residuals at opposite corners. The final
			// 8x8 tile has just one real pixel. Preserve core and tail flags.
			std::vector<Pair> input(hw * hh);
			input.front() = { 2, 4 };
			input.back() = { 3, 1 };
			const D3D11_SUBRESOURCE_DATA initial{ input.data(), hw * sizeof(Pair) };
			const Surface blue(commands.device, hw, hh, DXGI_FORMAT_R32G32_FLOAT, 0, &initial);
			const Storage args(commands.device, std::vector<UINT>(32), Storage::Kind::Raw);
			auto* ctx = commands.context;
			ctx->ClearUnorderedAccessViewFloat(fine.uav.Get(), Pixel{}.data());
			ID3D11ShaderResourceView* views[]{ args.srv.Get(), blue.srv.Get() };
			ID3D11UnorderedAccessView* targets[]{ fine.uav.Get(), tiles.uav.Get() };
			ctx->CSSetShaderResources(0, 2, views);
			ctx->CSSetUnorderedAccessViews(0, 2, targets, nullptr);
			ctx->CSSetShader(area.Get(), nullptr, 0);
			ctx->Dispatch(cols, rows, 1);
			ID3D11UnorderedAccessView* empty[2]{};
			ctx->CSSetUnorderedAccessViews(0, 2, empty, nullptr);
			ID3D11ShaderResourceView* clear[2]{};
			ctx->CSSetShaderResources(0, 2, clear);
			const auto values = fine.Read<float>(commands);
			Save("flare-area", values);
			for (UINT i = 0; i < hw * hh; ++i) {
				Expect(values[i], input[i][1], 0, "Ghost red");
				Expect(values[hw * hh + i], 0, 0, "Ghost green");
				Expect(values[2 * hw * hh + i], input[i][0], 0, "Ghost blue");
			}

			const auto flags = tiles.Read<UINT>(commands);
			for (UINT i = 0; i < flags.size(); ++i)
				Expect(flags[i], 0x10001u | ((!i || i == flags.size() - 1) ? 0x20000u : 0), 0, "Ghost occupancy");
			std::vector<float> converted;
			for (UINT flag : flags)
				converted.push_back(float(flag));
			Save("flare-tiles", converted);
		}

		// Every region in this chart owns both source components. The
		// unconstrained 3x3 core therefore filters the entire RGB sample.
		void WaveProbe(const std::vector<Pixel>& image, bool edge, UINT origin, bool mapped = false)
		{
			constexpr double kernel[]{ .25, .5, .25 };
			double peak = 0;
			UINT count = 0, largest = 0, first = 0, last = 0;
			const auto value = [&](int x, int y, UINT c) {
				if (mapped) {
					// The affine map places every tap at a texel or half-texel.
					const UINT a = UINT(x + 48) / 2, b = UINT(x + 49) / 2;
					const UINT u = UINT(y + 32) / 2, v = UINT(y + 33) / 2;
					return .25f * (Chart(a, u)[c] + Chart(a, v)[c] + Chart(b, u)[c] + Chart(b, v)[c]);
				}
				if (!edge && (x < 0 || x >= int(w) || y < 0 || y >= int(h)))
					return 0.f;
				return Chart(UINT(std::clamp(x, 0, int(w) - 1)), UINT(std::clamp(y, 0, int(h) - 1)))[c];
			};
			// A helper outside the mapping table samples its border. Only
			// complete quads have the affine derivative. Both GPU images still
			// compare all pixels, including the final row and column.
			for (UINT y = 0; y < (mapped ? h - 1 : h); ++y)
				for (UINT x = 0; x < (mapped ? w - 1 : w); ++x)
					for (UINT c = 0; c < 3; ++c) {
						double sum = 0;
						for (int j = -1; j <= 1; ++j)
							for (int i = -1; i <= 1; ++i)
								sum += kernel[i + 1] * kernel[j + 1] * value(int(x) + i, int(y) + j, c);
						const double expected = (value(int(x), int(y), c) + sum * .16) * (mapped ? 1. - .25 * c : 1.) + .03125;
						const double diff = std::abs(image[y * w + x][c] - expected);
						if (diff > peak) {
							peak = diff;
							largest = y * w + x;
						}
						if (diff > .0001) {
							++count;
							first += x == 0 || y == 0;
							last += x + 1 == w || y + 1 == h;
						}
					}
			if (mapped) {
				std::printf("Optics affine %s %u RGB peak %.9g at %u,%u\n", skyrim ? "Skyrim" : "FO4",
					3 * (w - 1) * (h - 1), peak, largest % w, largest / w);
				Expect(peak, 0, .0001, "Mapped wave gradient");
				return;
			}
			std::printf("Optics analytic %s %s origin %u above 1e-4 %u first %u last %u peak %.9g at %u,%u\n",
				skyrim ? "Skyrim" : "FO4", edge ? "clamp" : "border", origin, count, first, last, peak, largest % w, largest / w);
		}

		void SetWave(bool camera, bool wave)
		{
			lens::DiffractionParameters params;
			params.imageWidth = w;
			params.imageHeight = h;
			params.enabled = wave ? (camera ? 2.f : 1.f) : 0.f;
			params.starburst = { 10, .16f, 5.6f, 2 };
			commands.Constants(skyrim ? 4u : cs::render::kDiffractionConstantsSlot.first, params);
		}

		std::vector<Pixel> ShiftedDraw(ID3D11PixelShader* shader, const Surface& scene, ID3D11ShaderResourceView* second = nullptr)
		{
			const Surface shifted(commands.device, w + 1, h + 1, rgba, D3D11_BIND_RENDER_TARGET);
			const D3D11_VIEWPORT viewport{ 1, 1, float(w), float(h), 0, 1 };
			auto* ctx = commands.context;
			ctx->RSSetViewports(1, &viewport);
			ID3D11ShaderResourceView* views[]{ scene.srv.Get(), second };
			ctx->PSSetShaderResources(0, 2, views);
			ctx->PSSetShader(shader, nullptr, 0);
			ctx->OMSetRenderTargets(1, shifted.rtv.GetAddressOf(), nullptr);
			ctx->Draw(3, 0);
			ctx->OMSetRenderTargets(0, nullptr, nullptr);
			ID3D11ShaderResourceView* empty[2]{};
			ctx->PSSetShaderResources(0, 2, empty);
			const auto image = shifted.Read<Pixel>(ctx);
			std::vector<Pixel> result(w * h);
			for (UINT y = 0; y < h; ++y)
				std::copy_n(image.data() + (y + 1) * (w + 1) + 1, w, result.data() + y * w);
			return result;
		}

		void CheckMasks(const Surface& scene, const Surface& dark, const Surface& output,
			const std::vector<Pixel>& direct, const std::vector<Pixel>& mapped, const std::vector<Pixel>& moved)
		{
			// Run the actual cinematic entry with unit exposure and grading bypassed.
			const auto shader = commands.Pixel(root, "FO4/PostProcessing/Tonemap.ps.hlsl", "main", { { "NG", "1" } });
			auto* ctx = commands.context;
			cs::render::FO4SharedDataCB host{};
			host.PostOutput.z = 1;
			commands.Constants(cs::render::kFO4SharedDataSlot, host);
			commands.Constants(cs::render::kGradeCurveSlot.first, MakeGrade(Settings{}));
			commands.Constants(2, std::array<Pixel, 5>{ Pixel{}, Pixel{ 1, 1, .18f, .02f }, Pixel{ 1, 0, 1, 1 }, Pixel{}, Pixel{ 1, 1, 1, 1 } });
			commands.Constants(cs::render::kPostGradeSlot.first, GradeOutput{ {}, 1, { 1, 1, 1 }, -1, { 1, 1, 1 }, 1, 1 });
			ID3D11SamplerState* game[]{ clamp.Get(), clamp.Get(), clamp.Get(), clamp.Get() };
			ctx->PSSetSamplers(0, 4, game);
			ctx->PSSetShaderResources(2, 1, dark.srv.GetAddressOf());
			std::vector<Pixel> masks(w * h);
			for (UINT i = 0; i < w * h; ++i)
				if (((i % w) | (i / w)) & 1)
					masks[i][3] = 4.f / 255;
			const D3D11_SUBRESOURCE_DATA pixels{ masks.data(), w * sizeof(Pixel) };
			const Surface mask(commands.device, w, h, rgba, 0, &pixels);
			const auto draw = [&](const Surface& gameScene, UINT origin, bool pip, bool crop) {
				const Pixel scale{ 23.f / h, (h - 41.f) / h, 39.f / w, (w - 57.f) / w };
				commands.Constants(cs::render::kOpticsConstantsSlot.first, std::array<Pixel, 3>{ Pixel{ .25f, .5f, .75f, 0 }, crop ? scale : Pixel{}, Pixel{} });
				ctx->PSSetShaderResources(3, 1, (pip ? mask : dark).srv.GetAddressOf());
				if (origin)
					return ShiftedDraw(shader.Get(), gameScene, dark.srv.Get());
				commands.Draw(shader.Get(), output, gameScene.srv.Get(), dark.srv.Get());
				return output.Read<Pixel>(ctx);
			};
			bool mismatch = false;
			for (const bool camera : { false, true }) {
				SetWave(camera, true);
				for (const bool post : { false, true }) {
					// Poison the game input when the scene comes from PostScene. Only
					// a Pip-Boy return should still read that unprocessed colour.
					const auto& gameScene = post ? dark : scene;
					auto* view = post ? scene.srv.Get() : nullptr;
					ctx->PSSetShaderResources(cs::render::kPostSceneSlot.first, 1, &view);
					for (UINT origin : { 0u, 1u }) {
						const auto& reference = camera ? (origin ? moved : mapped) : direct;
						const auto base = draw(gameScene, origin, false, false);
						const auto pip = draw(gameScene, origin, true, false);
						const auto crop = draw(gameScene, origin, false, true);
						UINT badPip[2]{}, badCrop[2]{};
						double peak = 0;
						for (UINT i = 0; i < w * h; ++i) {
							const UINT x = i % w, y = i / w;
							const bool masked = x < 39 || x >= 57 || y < 23 || y >= 41;
							const Pixel original = post ? Pixel{ 0, 0, 0, 1 } : Chart(x, y);
							const bool pipBoy = masks[i][3] != 0;
							badPip[pipBoy] += pip[i] != (pipBoy ? original : base[i]);
							badCrop[masked] += crop[i] != (masked ? Pixel{ .25f, .5f, .75f, 1 } : base[i]);
							for (UINT c = 0; c < 3; ++c) {
								if (!std::isfinite(base[i][c]))
									throw std::runtime_error("Non-finite cinematic wave");
								peak = std::max(peak, std::abs(double(base[i][c]) - reference[i][c]));
							}
						}
						std::printf("Optics cinematic %s peak %.9g of %u pixels, Pip-Boy visible %u masked %u, border visible %u masked %u, source %s origin %u\n",
							camera ? "mapped" : "direct", peak, w * h, badPip[0], badPip[1], badCrop[0], badCrop[1], post ? "post" : "game", origin);
						mismatch |= peak > .0001 || badPip[0] || badPip[1] || badCrop[0] || badCrop[1];
					}
				}
			}
			if (mismatch)
				throw std::runtime_error("Cinematic diffraction differs with or without a mask");
		}

		std::vector<Snapshot> Run()
		{
			std::vector<Pixel> input(w * h);
			for (UINT i = 0; i < w * h; ++i)
				input[i] = Chart(i % w, i / w);
			const D3D11_SUBRESOURCE_DATA initial{ input.data(), w * sizeof(Pixel) };
			const Surface scene(commands.device, w, h, rgba, 0, &initial);
			if (!skyrim) {
				CheckLensExposure();
				CheckMappedGlare();
				CheckGlareTransfer();
				GlareInputs();
			}
			const auto glare = Glare(scene);
			PupilClock(scene);
			Film();
			Pupil();

			const lens::CameraTableParameters shape{};
			Bands map(commands.device, shape.width, shape.height, rgba);
			const auto prime = Camera("prime", map, 0, 5.6, lens::Infinity);
			if (prime == Camera("focus", map, 0, 5.6, 2000) ||
				prime == Camera("aperture", map, 0, 8, lens::Infinity))
				throw std::runtime_error("Camera ignored focus or aperture");
			const auto full = Camera("full", map, 0, 5.6, lens::Infinity, Gate::Full);
			const auto limited = Camera("limited", map, 0, 5.6, lens::Infinity, Gate::Limited);
			size_t darkFull = 0, darkLimited = 0;
			double fullSum = 0, limitedSum = 0;
			for (size_t i = 0; i < full.size(); ++i) {
				darkFull += full[i][2] == 0;
				darkLimited += limited[i][2] == 0;
				fullSum += full[i][2];
				limitedSum += limited[i][2];
			}
			std::printf("Optics gate 24 mm full %zu black %.9g mean, limited %zu black %.9g mean of %zu\n",
				darkFull, fullSum / double(full.size()), darkLimited, limitedSum / double(limited.size()), full.size());
			if (darkLimited > darkFull || full == limited)
				throw std::runtime_error("Invalid linked gate comparison");
			const auto zoom = Camera("zoom", map, 5, 8, lens::Infinity);
			if (prime == zoom)
				throw std::runtime_error("Camera ignored zoom model");

			Bands fine(commands.device, hw, hh, DXGI_FORMAT_R32_FLOAT);
			const Storage tiles(commands.device, std::vector<UINT>(cols * rows, 0x30001u));
			Ghosts(fine, tiles);

			// Supply a normalised 3x3 core and a known tail to isolate the
			// diffraction reconstruction from the optical table generator.
			std::vector<Pixel> weights;
			for (UINT c = 0; c < 3; ++c) {
				weights.push_back({ .0625f, .125f, .0625f });
				weights.push_back({ .125f, .25f, .125f });
				weights.push_back({ .0625f, .125f, .0625f });
				weights.push_back({ 0, 1, 1 });
			}
			const Storage kernel(commands.device, weights);
			const Storage regions(commands.device, std::vector<Pixel>(64 * 36, { 0, .25f, 1, 1 }));
			const Storage sources(commands.device, std::vector<Pixel>(7, { 0, 0, 0, 1 }));
			const Bands tail(commands.device, w, h, DXGI_FORMAT_R32_FLOAT);
			auto* ctx = commands.context;
			ctx->ClearUnorderedAccessViewFloat(tail.uav.Get(), Pixel{ .03125f }.data());
			const Surface output(commands.device, w, h, rgba, D3D11_BIND_RENDER_TARGET);
			const auto bind = [&](UINT source, UINT target, ID3D11ShaderResourceView* view) {
				ctx->PSSetShaderResources(skyrim ? source : target, 1, &view);
			};
			bind(10, 92, kernel.srv.Get());
			bind(11, 93, regions.srv.Get());
			bind(12, 94, sources.srv.Get());
			bind(13, 91, tiles.srv.Get());
			bind(14, 95, tail.srv.Get());
			// Skyrim picks a zero border for the physical lens alone, but clamps
			// when the local meter or regular flare owns the same sampler. A black
			// regular flare changes the route without adding any light of its own.
			const Surface dark(commands.device, hw, hh, rgba, D3D11_BIND_RENDER_TARGET);
			ctx->ClearRenderTargetView(dark.rtv.Get(), Pixel{}.data());
			const bool repeat = OpticsOption(L"FO4CS_OPTICS_REPEAT");
			bool unstable = false;
			const auto draw = [&](const char* name, bool camera, bool ghost, bool glow, bool wave, bool flare = false) {
				auto* sampler = flare ? clamp.Get() : border.Get();
				ctx->PSSetSamplers(skyrim ? 0 : cs::render::kLensSamplerSlot.first, 1, &sampler);
				bind(2, cs::render::kPostSceneSlot.first + 1, flare ? dark.srv.Get() : nullptr);
				bind(9, cs::render::kPostSceneSlot.first + 2, camera ? map.srv.Get() : nullptr);
				bind(8, 90, ghost ? fine.srv.Get() : nullptr);
				bind(3, cs::render::kPostSceneSlot.first + 3, glow ? glare.Get() : nullptr);
				std::array<Pixel, 5> data{};
				if (skyrim) {
					data[0] = { w, h, hw, hh };
					data[2] = { 0, 0, float(ghost), float(camera) };
				}
				if (flare)
					data[skyrim ? 1 : 4] = { 1, 1, 1, 1 };
				commands.Constants(3, data);
				SetWave(camera, wave);
				auto* ps = flare ? withFlare.Get() : composite.Get();
				commands.Draw(ps, output, scene.srv.Get());
				const auto image = output.Read<Pixel>(ctx);
				if (repeat) {
					commands.Draw(ps, output, scene.srv.Get());
					const bool different = output.Read<Pixel>(ctx) != image;
					std::printf("Optics repeat %s %s changed %u\n", skyrim ? "Skyrim" : "FO4", name, UINT(different));
					unstable |= different;
					if (wave && !camera) {
						WaveProbe(image, flare, 0);
						// Shift the same viewport by one pixel so the opposite edges
						// of the crop lie on incomplete derivative quads.
						WaveProbe(ShiftedDraw(ps, scene), flare, 1);
					}
				}
				Save(name, image);
				return image;
			};
			if (draw("identity", false, false, false, false) != input)
				throw std::runtime_error("Disabled optics changed the scene");
			const auto mapped = draw("mapping", true, false, false, false);
			const auto ghost = draw("ghost", false, true, false, false);
			const auto wave = draw("wave", false, false, false, true);
			const auto combine = [&](bool shared) {
				const auto waveOnly = draw(shared ? "camera-wave-clamp" : "camera-wave", true, false, false, true, shared);
				const auto baseline = draw(shared ? "camera-ghost-clamp" : "camera-ghost", true, true, false, true, shared);
				const auto result = draw(shared ? "combined-clamp" : "combined", true, true, true, true, shared);
				std::vector<Pixel> correction(w * h);
				if (skyrim) {
					const auto half = Read<Half>(glare.Get(), w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
					for (UINT i = 0; i < half.size(); ++i)
						for (UINT c = 0; c < 3; ++c)
							correction[i][c] = DirectX::PackedVector::XMConvertHalfToFloat(half[i][c]);
				} else {
					// Isolate direct lens transport by drawing the signed image
					// as the scene. Neither ghost nor wave tail belongs to it.
					bind(2, cs::render::kPostSceneSlot.first + 1, nullptr);
					bind(8, 90, nullptr);
					bind(3, cs::render::kPostSceneSlot.first + 3, nullptr);
					SetWave(true, false);
					commands.Draw(composite.Get(), output, glare.Get());
					correction = output.Read<Pixel>(ctx);
				}
				for (UINT i = 0; i < w * h; ++i)
					for (UINT c = 0; c < 3; ++c) {
						const float delta = std::max(-std::max(0.f, waveOnly[i][c]), correction[i][c]);
						const float value = baseline[i][c] + delta;
						Expect(result[i][c], value, 5e-7 * std::max(1.f, std::abs(baseline[i][c])), "Combined glare");
					}
				return result;
			};
			const auto combined = combine(false);
			const auto combinedClamp = combine(true);
			constexpr UINT centre = w * h / 2;
			const UINT size = map.width * map.height;
			for (UINT c = 0; c < 3; ++c) {
				const float gain = zoom[c * size + size / 2][2];
				Expect(mapped[centre][c], emitter[c] * gain, .001, "Mapped centre");
				Expect(wave[centre][c], emitter[c] * 1.16 + .03125, .001, "Wave centre");
			}
			if (ghost[centre] != emitter || ghost.front()[0] <= emitter[0] || ghost.back()[2] <= input.back()[2])
				throw std::runtime_error("Physical flare contribution missing or misplaced");
			if (combined == mapped || combined == wave)
				throw std::runtime_error("Combined optics contribution missing");

			// Negative control. If lens-only used the clamp sampler, these are
			// the changed RGB samples. The black flare itself must be neutral.
			if (draw("dark", false, false, false, false, true) != input)
				throw std::runtime_error("Black flare changed the image");
			const auto compare = [&](const char* name, const auto& direct, const auto& shared) {
				size_t changed = 0, interior = 0;
				float peak = 0;
				for (UINT i = 0; i < w * h; ++i) {
					const UINT x = i % w, y = i / w;
					for (UINT c = 0; c < 3; ++c) {
						const float diff = std::abs(direct[i][c] - shared[i][c]);
						if (diff != 0) {
							++changed;
							interior += x >= 4 && y >= 4 && x < w - 4 && y < h - 4;
							peak = std::max(peak, diff);
						}
					}
				}
				std::printf("Optics sampler %s %zu changed RGB, %zu interior, peak %.9g\n", name, changed, interior, peak);
				return changed;
			};
			compare("mapping", mapped, draw("mapping-clamp", true, false, false, false, true));
			if (!compare("ghost", ghost, draw("ghost-clamp", false, true, false, false, true)) ||
				!compare("wave", wave, draw("wave-clamp", false, false, false, true, true)) ||
				!compare("combined", combined, combinedClamp))
				throw std::runtime_error("Optics negative control did not detect the wrong sampler");
			if (repeat) {
				// The table samples halfway between texels in both axes, mapping
				// pixel (x,y) to (24+x/2,16+y/2) before the nine-tap convolution.
				map = Bands(commands.device, w + 1, h + 1, rgba);
				std::vector<Pixel> table(map.width * map.height);
				for (UINT c = 0; c < 3; ++c) {
					for (UINT i = 0; i < table.size(); ++i)
						table[i] = { (24.25f + .5f * float(i % map.width)) / w, (16.25f + .5f * float(i / map.width)) / h, 1.f - .25f * float(c), 1 };
					ctx->UpdateSubresource(map.texture.Get(), c, nullptr, table.data(), map.width * UINT(sizeof(Pixel)), 0);
				}
				const auto affine = draw("affine", true, false, false, true);
				WaveProbe(affine, false, 0, true);
				const auto moved = ShiftedDraw(composite.Get(), scene);
				Save("affine-shifted", moved);
				if (!skyrim)
					CheckMasks(scene, dark, output, wave, affine, moved);
			}
			ID3D11ShaderResourceView* empty[96]{};
			ctx->PSSetShaderResources(0, 96, empty);
			if (unstable)
				throw std::runtime_error("Repeated optical composite changed");
			return std::move(images);
		}
	};
}

void CheckOptics(const std::filesystem::path& root)
{
	using namespace cs::shader_test;
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> ctx;
	const bool hardware = OpticsOption(L"FO4CS_OPTICS_SPECTRUM") && OpticsOption(L"FO4CS_OPTICS_HARDWARE");
	const auto driver = hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
	Verify(D3D11CreateDevice(nullptr, driver, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &ctx));
	if (hardware) {
		ComPtr<IDXGIDevice> dxgi;
		ComPtr<IDXGIAdapter> adapter;
		DXGI_ADAPTER_DESC desc{};
		Verify(device.As(&dxgi));
		Verify(dxgi->GetAdapter(&adapter));
		Verify(adapter->GetDesc(&desc));
		std::printf("Optics hardware adapter %ls (%04x:%04x)\n", desc.Description, desc.VendorId, desc.DeviceId);
	}
	const Passes commands{ device.Get(), ctx.Get() };
	CheckVignette(commands, root);
	const auto actual = Optics(commands, root, false, hardware).Run();
	constexpr auto key = L"FO4CS_SKYRIM_SHADER_ROOT";
	const auto size = GetEnvironmentVariableW(key, nullptr, 0);
	if (!size)
		return;
	std::wstring path(size, L'\0');
	if (GetEnvironmentVariableW(key, path.data(), size) != size - 1)
		throw std::runtime_error("Cannot read FO4CS_SKYRIM_SHADER_ROOT");
	path.resize(size - 1);
	if (std::filesystem::equivalent(root, path))
		throw std::runtime_error("Optics reference must be a separate Skyrim shader tree");
	const auto original = Optics(commands, path, true, hardware).Run();
	if (actual.size() != original.size() || actual.empty())
		throw std::runtime_error("Optics image count differs");

	bool mismatch = false;
	for (size_t i = 0; i < actual.size(); ++i) {
		const auto& a = actual[i];
		const auto& b = original[i];
		// Unequal-size glare fields and their composite are checked against
		// each renderer's own extraction and reconstruction above. Keep the
		// raw differences visible and compare aligned inputs directly.
		const bool analytic = a.name.starts_with("glare-IFFT-") || a.name.starts_with("glare-FP16-") ||
		                      a.name == "combined" || a.name == "combined-clamp";
		if (a.name != b.name || a.values.size() != b.values.size() || a.values.empty())
			throw std::runtime_error("Optics image layout differs");
		float peak = 0;
		size_t changed = 0, unexpected = 0;
		for (size_t k = 0; k < a.values.size(); ++k) {
			peak = std::max(peak, std::abs(a.values[k] - b.values[k]));
			changed += a.values[k] != b.values[k];
			if (a.name == "aligned-FP16")
				unexpected += std::max(0.f, a.values[k]) != b.values[k];
			else if (!analytic)
				unexpected += a.values[k] != b.values[k];
		}
		std::printf("Optics %s %s vs Skyrim, %zu of %zu channels differ, peak %.9g\n",
			hardware ? "hardware" : "WARP", a.name.c_str(), changed, a.values.size(), peak);
		if (analytic)
			std::printf("  independent energy or composite checks (different resampling)\n");
		else if (changed)
			std::printf("  %zu unexpected after signed glare correction\n", unexpected);
		if (unexpected && a.values.size() == w * h * 4) {
			size_t first = 0, last = 0, at = 0;
			for (size_t p = 0; p < a.values.size(); ++p)
				if (a.values[p] != b.values[p]) {
					const auto x = p / 4 % w, y = p / 4 / w;
					first += x == 0 || y == 0;
					last += x + 1 == w || y + 1 == h;
					if (std::abs(a.values[p] - b.values[p]) == peak)
						at = p;
				}
			std::printf("Optics mismatch %s first %zu last %zu peak at %zu,%zu band %zu FO4 %.9g Skyrim %.9g\n",
				a.name.c_str(), first, last, at / 4 % w, at / 4 / w, at % 4, a.values[at], b.values[at]);
		}
		mismatch |= unexpected != 0;
	}
	if (mismatch)
		throw std::runtime_error("Optics differs from Skyrim");
}
