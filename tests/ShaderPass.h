#pragma once

#include "ShaderTestCache.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace cs::shader_test
{
	using Microsoft::WRL::ComPtr;
	using Defines = std::vector<std::pair<const char*, const char*>>;

	inline void Verify(HRESULT result)
	{
		if (FAILED(result))
			throw std::runtime_error("D3D11 pass test error " + std::to_string(result));
	}

	struct Surface
	{
		UINT width{}, height{};
		ComPtr<ID3D11Texture2D> texture;
		ComPtr<ID3D11ShaderResourceView> srv;
		ComPtr<ID3D11RenderTargetView> rtv;
		ComPtr<ID3D11UnorderedAccessView> uav;

		Surface(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT format, UINT flags, const D3D11_SUBRESOURCE_DATA* data = nullptr) :
			width(w), height(h)
		{
			D3D11_TEXTURE2D_DESC desc{ w, h, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, flags | D3D11_BIND_SHADER_RESOURCE };
			Verify(device->CreateTexture2D(&desc, data, &texture));
			Verify(device->CreateShaderResourceView(texture.Get(), nullptr, &srv));
			if (flags & D3D11_BIND_RENDER_TARGET)
				Verify(device->CreateRenderTargetView(texture.Get(), nullptr, &rtv));
			if (flags & D3D11_BIND_UNORDERED_ACCESS)
				Verify(device->CreateUnorderedAccessView(texture.Get(), nullptr, &uav));
		}

		template <class Pixel>
		std::vector<Pixel> Read(ID3D11DeviceContext* context) const
		{
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			desc.Usage = D3D11_USAGE_STAGING;
			desc.BindFlags = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			ComPtr<ID3D11Device> device;
			context->GetDevice(&device);
			ComPtr<ID3D11Texture2D> copy;
			Verify(device->CreateTexture2D(&desc, nullptr, &copy));
			context->CopyResource(copy.Get(), texture.Get());
			std::vector<Pixel> result(width * height);
			D3D11_MAPPED_SUBRESOURCE data{};
			Verify(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &data));
			for (UINT row = 0; row < height; ++row)
				std::memcpy(result.data() + row * width, static_cast<const char*>(data.pData) + data.RowPitch * row, sizeof(Pixel) * width);
			context->Unmap(copy.Get(), 0);
			return result;
		}
	};

	struct Passes
	{
		ID3D11Device* device;
		ID3D11DeviceContext* context;

		static ComPtr<ID3DBlob> Code(const std::filesystem::path& root, const std::filesystem::path& file,
			const char* profile, const char* entry, const Defines& defs)
		{
			std::string error;
			auto blob = CompileToBlob(root / file, defs, profile, &error, root, entry);
			if (!blob)
				throw std::runtime_error(file.string() + " " + entry + " " + error);
			return blob;
		}

		ComPtr<ID3D11PixelShader> Pixel(const std::filesystem::path& root, const std::filesystem::path& file,
			const char* entry = "main", const Defines& defs = {}) const
		{
			auto blob = Code(root, file, "ps_5_0", entry, defs);
			ComPtr<ID3D11PixelShader> shader;
			Verify(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
			return shader;
		}

		ComPtr<ID3D11ComputeShader> Compute(const std::filesystem::path& root, const std::filesystem::path& file,
			const char* entry = "main", const Defines& defs = {}) const
		{
			auto blob = Code(root, file, "cs_5_0", entry, defs);
			ComPtr<ID3D11ComputeShader> shader;
			Verify(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
			return shader;
		}

		void Triangle(const std::filesystem::path& root) const
		{
			auto blob = Code(root, "PostProcessing/fullscreen.hlsli", "vs_5_0", "FullscreenTriangleVS", {});
			ComPtr<ID3D11VertexShader> vertex;
			Verify(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vertex));
			context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			context->VSSetShader(vertex.Get(), nullptr, 0);
		}

		template <class Data>
		void Constants(UINT slot, const Data& values) const
		{
			static_assert(sizeof(Data) % 16 == 0);
			D3D11_BUFFER_DESC desc{ sizeof(values), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
			D3D11_SUBRESOURCE_DATA initial{ &values };
			ComPtr<ID3D11Buffer> buffer;
			Verify(device->CreateBuffer(&desc, &initial, &buffer));
			context->PSSetConstantBuffers(slot, 1, buffer.GetAddressOf());
			context->CSSetConstantBuffers(slot, 1, buffer.GetAddressOf());
		}

		void Draw(ID3D11PixelShader* shader, const Surface& target, ID3D11ShaderResourceView* first, ID3D11ShaderResourceView* second = nullptr) const
		{
			const D3D11_VIEWPORT area{ 0, 0, float(target.width), float(target.height), 0, 1 };
			context->RSSetViewports(1, &area);
			ID3D11ShaderResourceView* views[]{ first, second };
			context->PSSetShaderResources(0, 2, views);
			context->PSSetShader(shader, nullptr, 0);
			context->OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
			context->Draw(3, 0);
			context->OMSetRenderTargets(0, nullptr, nullptr);
			ID3D11ShaderResourceView* empty[2]{};
			context->PSSetShaderResources(0, 2, empty);
		}

		void Dispatch(ID3D11ComputeShader* shader, const Surface& target, UINT group,
			ID3D11ShaderResourceView* first, ID3D11ShaderResourceView* second = nullptr) const
		{
			ID3D11ShaderResourceView* views[]{ first, second };
			context->CSSetShaderResources(0, 2, views);
			context->CSSetShader(shader, nullptr, 0);
			context->CSSetUnorderedAccessViews(0, 1, target.uav.GetAddressOf(), nullptr);
			context->Dispatch((target.width + group - 1) / group, (target.height + group - 1) / group, 1);
			ID3D11UnorderedAccessView* nullOutput{};
			context->CSSetUnorderedAccessViews(0, 1, &nullOutput, nullptr);
			ID3D11ShaderResourceView* empty[2]{};
			context->CSSetShaderResources(0, 2, empty);
		}
	};
}
