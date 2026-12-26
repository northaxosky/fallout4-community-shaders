#pragma once

#include "PostProcessingValues.h"
#include "Utils/CSBuffer.h"

namespace cs::features::post_processing
{
	class Camera
	{
	public:
		Camera(ID3D11Device* a_device, ID3D11PixelShader* a_tonemap);
		static CameraOptics ReadOptics(const Settings& a_settings) noexcept;
		void Bind(ID3D11DeviceContext* a_context, const Settings& a_settings);
		static void Bypass(ID3D11DeviceContext* a_context) noexcept;

	private:
		struct Constants
		{
			DirectX::XMFLOAT4 screen, lens, aberration, softness, noise;
		};
		struct Optics
		{
			DirectX::XMFLOAT4 color;
			std::array<float, 4> border;
			UINT width, height, camera, pad;
		};
		struct Border
		{
			DirectX::XMFLOAT4 color;
			std::array<float, 4> scale;
			DirectX::XMFLOAT4 dimensions;
		};
		static_assert(sizeof(Constants) == 80 && sizeof(Optics) == 48 && sizeof(Border) == 48);

		void ClearBorderMotion(ID3D11DeviceContext* a_context, const Optics& a_optics);

		ID3D11ShaderResourceView* Draw(ID3D11DeviceContext* a_context, const Settings& a_settings, UINT a_width, UINT a_height);

		winrt::com_ptr<ID3D11DeviceContext> _commands;
		winrt::com_ptr<ID3D11VertexShader> _vertex;
		winrt::com_ptr<ID3D11PixelShader> _tonemap, _lens, _finish;
		buffer::CachedConstantBuffer<Constants> _constants;
		buffer::CachedConstantBuffer<Optics> _optics;
		buffer::CachedConstantBuffer<Border> _border;
		winrt::com_ptr<ID3D11ComputeShader> _clearMotion;
		std::unique_ptr<buffer::Texture2D> _color, _distorted;
	};
}
