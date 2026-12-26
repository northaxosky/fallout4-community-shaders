#include "Render/SubstrateSlots.h"
#include "ShaderTestCache.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace
{
	using Microsoft::WRL::ComPtr;
	using Pixel = std::array<float, 4>;
	using Motion = std::array<std::uint16_t, 2>;
	constexpr UINT width = 13, height = 7, pitch = 16, rows = 8;
	constexpr Motion moving{ 0x3c00, 0xbc00 };
	constexpr Pixel guard{ 6, 7, 8, 9 };
	constexpr Pixel source{ .125f, .375f, .25f, 1 };
	constexpr Pixel camera{ .5f, .25f, .75f, 1 };
	constexpr Pixel crop{ .25f, .75f, .5f, 1 };

	void Check(HRESULT hr)
	{
		if (FAILED(hr))
			throw std::runtime_error("Border WARP error " + std::to_string(hr));
	}

	struct Border
	{
		Pixel color, scale, dimensions;
	};
	struct Optics
	{
		Pixel color, scale;
		UINT w, h, camera, pad;
	};
	static_assert(sizeof(Border) == 48 && sizeof(Optics) == 48);

	struct BorderTexture
	{
		ComPtr<ID3D11Texture2D> texture, staging;
		ComPtr<ID3D11ShaderResourceView> view;
		ComPtr<ID3D11UnorderedAccessView> output;

		BorderTexture(ID3D11Device* device, DXGI_FORMAT format, bool writable)
		{
			D3D11_TEXTURE2D_DESC desc{ pitch, rows, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
			if (writable)
				desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
			Check(device->CreateTexture2D(&desc, nullptr, &texture));
			Check(device->CreateShaderResourceView(texture.Get(), nullptr, &view));
			if (writable) {
				Check(device->CreateUnorderedAccessView(texture.Get(), nullptr, &output));
				desc.BindFlags = 0;
				desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				desc.Usage = D3D11_USAGE_STAGING;
				Check(device->CreateTexture2D(&desc, nullptr, &staging));
			}
		}

		template <class T>
		void Fill(ID3D11DeviceContext* ctx, T value)
		{
			std::array<T, pitch * rows> pixels{};
			pixels.fill(value);
			ctx->UpdateSubresource(texture.Get(), 0, nullptr, pixels.data(), pitch * sizeof(T), 0);
		}

		template <class T>
		auto Read(ID3D11DeviceContext* ctx)
		{
			std::array<T, pitch * rows> result{};
			ctx->CopyResource(staging.Get(), texture.Get());
			D3D11_MAPPED_SUBRESOURCE data{};
			Check(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &data));
			for (UINT i = 0; i < rows; ++i)
				std::memcpy(result.data() + i * pitch, static_cast<const char*>(data.pData) + i * data.RowPitch, pitch * sizeof(T));
			ctx->Unmap(staging.Get(), 0);
			return result;
		}
	};
}

void CheckBorders(const std::filesystem::path& root)
{
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	Check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
	const auto compile = [&](const std::filesystem::path& path) {
		std::string error;
		auto blob = cs::shader_test::CompileToBlob(path, {}, "cs_5_0", &error, root);
		if (!blob)
			throw std::runtime_error("Border probe compilation failed. " + error);
		ComPtr<ID3D11ComputeShader> shader;
		Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
		return shader;
	};
	auto upstreamMotion = compile(root / "PostProcessing/Border/border_clear_mv.cs.hlsl");
	auto motionShader = compile(root / "FO4/PostProcessing/BorderMotion.cs.hlsl");
	auto outputShader = compile(std::filesystem::path(FO4CS_TEST_SHADER_DIR) / "Border.hlsl");
	ComPtr<ID3D11ComputeShader> reference;
	constexpr auto env = L"FO4CS_SKYRIM_SHADER_ROOT";
	if (auto length = GetEnvironmentVariableW(env, nullptr, 0)) {
		std::wstring directory(length, L'\0');
		if (GetEnvironmentVariableW(env, directory.data(), length) != length - 1)
			throw std::runtime_error("Cannot read FO4CS_SKYRIM_SHADER_ROOT");
		directory.resize(length - 1);
		reference = compile(std::filesystem::path(directory) / "PostProcessing/Border/border.cs.hlsl");
	}
	BorderTexture depth(device.Get(), DXGI_FORMAT_R32_FLOAT, false), motion(device.Get(), DXGI_FORMAT_R16G16_FLOAT, true);
	BorderTexture image(device.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, false), filtered(device.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, false);
	BorderTexture actual(device.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, true);
	std::array<float, pitch * rows> depths{};
	for (UINT i = 0; i < depths.size(); ++i)
		depths[i] = (i % 5) * .25f;
	auto* ctx = context.Get();
	ctx->UpdateSubresource(depth.texture.Get(), 0, nullptr, depths.data(), pitch * sizeof(float), 0);
	image.Fill(ctx, source);
	filtered.Fill(ctx, camera);
	const auto constants = [&](UINT slot, const auto& value) {
		D3D11_BUFFER_DESC desc{ sizeof(value), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
		D3D11_SUBRESOURCE_DATA contents{ &value };
		ComPtr<ID3D11Buffer> buffer;
		Check(device->CreateBuffer(&desc, &contents, &buffer));
		ctx->CSSetConstantBuffers(slot, 1, buffer.GetAddressOf());
	};
	const auto dispatch = [&](ID3D11ComputeShader* shader, BorderTexture& texture) {
		ctx->CSSetShader(shader, nullptr, 0);
		ctx->CSSetUnorderedAccessViews(0, 1, texture.output.GetAddressOf(), nullptr);
		ctx->Dispatch((pitch + 7) / 8, (rows + 7) / 8, 1);
		ID3D11UnorderedAccessView* empty{};
		ctx->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
	};

	BorderTexture mask(device.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, false);
	mask.Fill(ctx, Pixel{});
	D3D11_SAMPLER_DESC sampler{};
	sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampler.MaxAnisotropy = 1;
	sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sampler.MaxLOD = D3D11_FLOAT32_MAX;
	ComPtr<ID3D11SamplerState> linear;
	Check(device->CreateSamplerState(&sampler, &linear));
	const auto clearMotion = [&](UINT w, UINT h, bool hasMask = true, bool hasSampler = true) {
		constants(1, Pixel{ float(w), float(h), 1.f / w, 1.f / h });
		auto* view = hasMask ? mask.view.Get() : nullptr;
		auto* state = hasSampler ? linear.Get() : nullptr;
		ctx->CSSetShaderResources(3, 1, &view);
		ctx->CSSetSamplers(3, 1, &state);
		motion.Fill(ctx, moving);
		dispatch(motionShader.Get(), motion);
		return motion.Read<Motion>(ctx);
	};

	constexpr Pixel sides{ .20f, .25f, .18f, .31f };
	std::size_t checks = 0;
	for (bool enabled : { false, true }) {
		for (float threshold : { 0.f, .5f, 1.f }) {
			for (bool hasCamera : { false, true }) {
				const Pixel color{ crop[0], crop[1], crop[2], threshold };
				const Pixel scale = enabled ? sides : Pixel{};
				constants(1, Border{ color, scale, { width, height, 1.f / width, 1.f / height } });
				constants(cs::render::kOpticsConstantsSlot, Optics{ color, scale, width, height, hasCamera ? 1u : 0u, 0 });
				motion.Fill(ctx, moving);
				ctx->CSSetShaderResources(0, 1, depth.view.GetAddressOf());
				dispatch(upstreamMotion.Get(), motion);
				actual.Fill(ctx, guard);
				ctx->CSSetShaderResources(0, 1, image.view.GetAddressOf());
				ID3D11ShaderResourceView* optics[]{ filtered.view.Get(), depth.view.Get() };
				ctx->CSSetShaderResources(cs::render::kOpticsSlot, 2, optics);
				dispatch(outputShader.Get(), actual);
				const auto colors = actual.Read<Pixel>(ctx);
				const auto expectedMotion = motion.Read<Motion>(ctx);
				if (reference) {
					actual.Fill(ctx, guard);
					ID3D11ShaderResourceView* resources[]{ hasCamera ? filtered.view.Get() : image.view.Get(), depth.view.Get() };
					ctx->CSSetShaderResources(0, 2, resources);
					dispatch(reference.Get(), actual);
					if (colors != actual.Read<Pixel>(ctx))
						throw std::runtime_error("Border colour differs from the Skyrim dispatch");
				}
				const auto vectors = clearMotion(width, height);
				if (vectors != expectedMotion)
					throw std::runtime_error("Native unmasked motion differs from the Skyrim dispatch");
				for (UINT y = 0; y < rows; ++y) {
					for (UINT x = 0; x < pitch; ++x) {
						const auto i = y * pitch + x;
						const float u = (x + .5f) / width;
						const float v = (y + .5f) / height;
						const bool valid = x < width && y < height;
						const bool edge = v < scale[0] || v > 1 - scale[1] || u < scale[2] || u > 1 - scale[3];
						const bool cover = valid && edge && (threshold == 0 || depths[i] > threshold);
						if (vectors[i] != (cover ? Motion{} : moving) || colors[i] != (!valid ? guard : cover ? crop :
																									hasCamera ? camera :
																												source))
							throw std::runtime_error("Border colour, depth test or frame generation motion mismatch at " + std::to_string(i));
						++checks;
					}
				}
			}
		}
	}

	// Resolve actual FO4 world and first-person partitions. Raw .502 crosses below .5,
	// while first-person .006 crosses above it with identity camera transforms.
	ctx->ClearState();
	constexpr std::array raw{ .502f, .508f, .002f, .006f };
	constexpr std::array classes{ 0.f, 4.f, 4.125f, 3.625f, 4.375f };
	std::array<Pixel, pitch * rows> masks{};
	for (UINT i = 0; i < depths.size(); ++i) {
		depths[i] = raw[i % raw.size()];
		masks[i][3] = classes[(i / pitch + i % pitch) % classes.size()] / 255.f;
	}
	ctx->UpdateSubresource(depth.texture.Get(), 0, nullptr, depths.data(), pitch * sizeof(float), 0);
	ctx->UpdateSubresource(mask.texture.Get(), 0, nullptr, masks.data(), pitch * sizeof(Pixel), 0);
	struct Canonical
	{
		std::array<float, 16> nearInverse, worldProjection;
		UINT allocation[2], active[2];
	};
	constexpr std::array<float, 16> identity{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	constants(0, Canonical{ identity, identity, { pitch, rows }, { pitch, rows } });
	BorderTexture resolved(device.Get(), DXGI_FORMAT_R32_FLOAT, true);
	auto resolve = compile(root / "FO4/CanonicalDepthCS.hlsl");
	ctx->CSSetShaderResources(0, 1, depth.view.GetAddressOf());
	dispatch(resolve.Get(), resolved);

	for (float threshold : { 0.f, .5f }) {
		const Pixel color{ crop[0], crop[1], crop[2], threshold };
		constants(cs::render::kOpticsConstantsSlot, Optics{ color, sides, pitch, rows, 0, 0 });
		auto* cinematic = threshold == 0 ? nullptr : resolved.view.Get();
		ctx->CSSetShaderResources(cs::render::kOpticsSlot.first + 1, 1, &cinematic);
		ctx->CSSetShaderResources(0, 1, image.view.GetAddressOf());
		dispatch(outputShader.Get(), actual);
		const auto colors = actual.Read<Pixel>(ctx);
		ctx->CSSetShaderResources(0, 1, depth.view.GetAddressOf());
		for (bool scaled : { false, true }) {
			const UINT w = scaled ? width : pitch, h = scaled ? height : rows;
			const auto vectors = clearMotion(w, h);
			const auto noMask = clearMotion(w, h, false);
			const auto noSampler = clearMotion(w, h, true, false);
			const auto neither = clearMotion(w, h, false, false);
			for (UINT i = 0; i < vectors.size(); ++i) {
				const UINT x = i % pitch, y = i / pitch;
				bool clear = false;
				bool covered = false;
				if (x < w && y < h) {
					const UINT px = ((2 * x + 1) * pitch) / (2 * w);
					const UINT py = ((2 * y + 1) * rows) / (2 * h);
					const UINT pixel = py * pitch + px;
					const float u = (px + .5f) / pitch, v = (py + .5f) / rows;
					const bool edge = v < sides[0] || v > 1 - sides[1] || u < sides[2] || u > 1 - sides[3];
					const float d = depths[pixel];
					const float z = d <= .01f ? d * 100.f : d * 1.01f - .01f;
					covered = edge && (threshold == 0 || z > threshold);
					if (colors[pixel] != (covered ? crop : source))
						throw std::runtime_error("Cinematic border depth mismatch at " + std::to_string(pixel));
					const float material = masks[pixel][3] * 255.f;
					clear = covered && !(material > 3.75f && material < 4.25f);
				}
				if (noMask[i] != (covered ? Motion{} : moving) || neither[i] != noMask[i] || noSampler[i] != vectors[i])
					throw std::runtime_error("Border motion with empty mask or sampler at " + std::to_string(i));
				if (vectors[i] != (clear ? Motion{} : moving))
					throw std::runtime_error("Border motion mismatch at " + std::to_string(i) +
											 " for width " + std::to_string(w) + " and threshold " + std::to_string(threshold));
				checks += 4;
			}
		}
	}
	std::printf("Border checks passed for %zu pixels including RG16F motion, camera, scaled depth, Pip-Boy and empty slots, Skyrim colour reference %s\n",
		checks, reference ? "checked" : "not supplied");
}
