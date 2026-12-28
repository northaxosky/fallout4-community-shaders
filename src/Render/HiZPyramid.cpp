#include "Render/HiZPyramid.h"

#include "Render/ComputePasses.h"
#include "Utils/CSUtil.h"

#include <format>

namespace cs::render
{
	namespace
	{
		struct BaseConstants
		{
			std::uint32_t sourceSize[2];
			std::uint32_t paddedSize[2];
			float invTextureSize[2];
			std::uint32_t useTerrainDepth;
			std::uint32_t pad;
		};
		static_assert(sizeof(BaseConstants) == 32);

		struct ReduceConstants
		{
			std::uint32_t sourceSize[2];
			std::uint32_t outputMips;
			std::uint32_t groups;
		};
		static_assert(sizeof(ReduceConstants) == 16);
	}

	void HiZPyramid::Create(ID3D11Device* a_device, std::string_view a_owner)
	{
		_basePass = std::format("{}::HiZBase", a_owner);
		_reducePass = std::format("{}::HiZReduce", a_owner);
		_base = util::RequireComputeShader("HiZPyramid/Base.CS", L"Data\\Shaders\\Common\\HiZ\\GrassHiZCS.hlsl");
		_reduce = util::RequireComputeShader("HiZPyramid/Reduce.CS", L"Data\\Shaders\\Common\\HiZ\\SPD.hlsl");

		_baseConstants = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<BaseConstants>());
		_baseConstants->SetName("HiZPyramid::Base.CB");
		_reduceConstants = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<ReduceConstants>());
		_reduceConstants->SetName("HiZPyramid::Reduce.CB");

		D3D11_SAMPLER_DESC sampler{};
		sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
		sampler.MaxLOD = D3D11_FLOAT32_MAX;
		DX::ThrowIfFailed(a_device->CreateSamplerState(&sampler, _sampler.put()));
	}

	void HiZPyramid::CreateTexture(ID3D11Device* a_device, std::uint32_t a_width, std::uint32_t a_height)
	{
		auto texture = CreateComputeTexture(a_width, a_height, DXGI_FORMAT_R32_FLOAT, "HiZPyramid", kReducedMips + 1);

		// A mip 0 view cannot overlap the reduction's output views.
		winrt::com_ptr<ID3D11ShaderResourceView> baseView;
		D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
		srv.Format = DXGI_FORMAT_R32_FLOAT;
		srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srv.Texture2D.MipLevels = 1;
		DX::ThrowIfFailed(a_device->CreateShaderResourceView(texture->resource.get(), &srv, baseView.put()));

		std::vector<winrt::com_ptr<ID3D11UnorderedAccessView>> mipViews(texture->desc.MipLevels);
		for (std::uint32_t mip = 0; mip < mipViews.size(); ++mip) {
			D3D11_UNORDERED_ACCESS_VIEW_DESC uav{};
			uav.Format = DXGI_FORMAT_R32_FLOAT;
			uav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
			uav.Texture2D.MipSlice = mip;
			DX::ThrowIfFailed(a_device->CreateUnorderedAccessView(texture->resource.get(), &uav, mipViews[mip].put()));
			annotation::SetName(mipViews[mip].get(), std::format("HiZPyramid.Mip{}.UAV", mip));
		}

		_texture = std::move(texture);
		_baseView = std::move(baseView);
		_mipViews = std::move(mipViews);
	}

	void HiZPyramid::Build(ID3D11Device* a_device, ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_depth, Extent a_rendered)
	{
		winrt::com_ptr<ID3D11Resource> resource;
		a_depth->GetResource(resource.put());
		D3D11_TEXTURE2D_DESC depth{};
		resource.try_as<ID3D11Texture2D>()->GetDesc(&depth);

		// Sized for the full texture, so dynamic resolution never reallocates it.
		const auto padded = [](std::uint32_t a_size) {
			return ((a_size + kDownsample - 1) / kDownsample + kTile - 1) & ~(kTile - 1);
		};
		const auto width = padded(depth.Width);
		const auto height = padded(depth.Height);
		if (!_texture || _texture->desc.Width != width || _texture->desc.Height != height)
			CreateTexture(a_device, width, height);
		_uvScale = {
			static_cast<float>(a_rendered.width) / kDownsample,
			static_cast<float>(a_rendered.height) / kDownsample
		};

		ComputePasses passes{ a_context };
		_baseConstants->Update(BaseConstants{
			.sourceSize = { a_rendered.width, a_rendered.height },
			.paddedSize = { width, height },
			.invTextureSize = { 1.0f / static_cast<float>(depth.Width), 1.0f / static_cast<float>(depth.Height) } });
		auto* sampler = _sampler.get();
		auto* constants = _baseConstants->CB();
		a_context->CSSetSamplers(0, 1, &sampler);
		a_context->CSSetConstantBuffers(0, 1, &constants);
		passes.Run(_base.get(), { a_depth }, { _mipViews[0].get() }, width, height, 8, _basePass);

		_reduceConstants->Update(ReduceConstants{
			.sourceSize = { width, height },
			.outputMips = MipCount() - 1,
			.groups = (width / kTile) * (height / kTile) });
		constants = _reduceConstants->CB();
		a_context->CSSetConstantBuffers(0, 1, &constants);
		ID3D11UnorderedAccessView* outputs[kReducedMips]{};
		for (std::uint32_t mip = 1; mip < MipCount(); ++mip)
			outputs[mip - 1] = _mipViews[mip].get();
		passes.Run(_reduce.get(), { _baseView.get() }, outputs, width, height, kTile, _reducePass);
	}
}
