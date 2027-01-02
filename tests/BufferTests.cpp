#include "Check.h"
#include "Utils/CSBuffer.h"

#include <array>
#include <tuple>

namespace
{
	bool Rejected(auto a_call)
	{
		try {
			a_call();
		} catch (HRESULT result) {
			return result == E_INVALIDARG;
		}
		return false;
	}

	void TestUploads(ID3D11Device* a_device, ID3D11DeviceContext* a_context)
	{
		using cs::buffer::ConstantBuffer;
		using cs::buffer::ConstantBufferDesc;
		CHECK(Rejected([] { std::ignore = ConstantBufferDesc(0, false); }));
		CHECK(Rejected([] { std::ignore = ConstantBufferDesc(17, false); }));

		// Keep the backing storage large enough even if a size check regresses.
		std::array<std::uint32_t, 32> data{};
		for (std::uint32_t i = 0; i < data.size(); ++i)
			data[i] = 0x01234567u + i;

		// The batch renderer uploads one float4 for draws and seven for culling.
		for (const auto size : { 16u, 112u }) {
			const auto fixedDesc = ConstantBufferDesc(size, false);
			const auto dynamicDesc = ConstantBufferDesc(size);
			const auto paddedSize = size == 16 ? 64u : 128u;
			CHECK(fixedDesc.ByteWidth == size && fixedDesc.Usage == D3D11_USAGE_DEFAULT);
			CHECK(dynamicDesc.ByteWidth == paddedSize && dynamicDesc.Usage == D3D11_USAGE_DYNAMIC);
			if (fixedDesc.ByteWidth != size || fixedDesc.Usage != D3D11_USAGE_DEFAULT || dynamicDesc.ByteWidth != paddedSize)
				continue;

			const auto checkUpload = [&](ConstantBuffer& a_buffer) {
				a_buffer.Update(data.data(), size);
				D3D11_BUFFER_DESC staging{};
				a_buffer.CB()->GetDesc(&staging);
				staging.Usage = D3D11_USAGE_STAGING;
				staging.BindFlags = 0;
				staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				winrt::com_ptr<ID3D11Buffer> readback;
				DX::ThrowIfFailed(a_device->CreateBuffer(&staging, nullptr, readback.put()));
				a_context->CopyResource(readback.get(), a_buffer.CB());
				D3D11_MAPPED_SUBRESOURCE mapped{};
				DX::ThrowIfFailed(a_context->Map(readback.get(), 0, D3D11_MAP_READ, 0, &mapped));
				CHECK(std::memcmp(mapped.pData, data.data(), size) == 0);
				a_context->Unmap(readback.get(), 0);
			};

			ConstantBuffer fixed(fixedDesc);
			checkUpload(fixed);
			CHECK(Rejected([&] { fixed.Update(data.data(), size - 4); }));
			CHECK(Rejected([&] { fixed.Update(data.data(), size + 4); }));

			ConstantBuffer dynamic(dynamicDesc);
			checkUpload(dynamic);
		}
	}
}

int main()
{
	winrt::com_ptr<ID3D11Device> device;
	winrt::com_ptr<ID3D11DeviceContext> context;
	try {
		DX::ThrowIfFailed(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
			D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
		*RE::BSGraphics::GetRendererData() = { device.get(), context.get() };
		TestUploads(device.get(), context.get());
	} catch (HRESULT result) {
		CHECK_HR(result);
	}
	return cs::tests::failures != 0;
}
