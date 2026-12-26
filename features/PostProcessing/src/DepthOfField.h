#pragma once

#include "BokehMask.h"
#include "PostProcessingValues.h"
#include "Render/ComputePasses.h"

namespace cs::features::post_processing
{
	class DepthOfField
	{
	public:
		DepthOfField();
		ID3D11ShaderResourceView* CircleOfConfusion() const { return _fullCoC->srv.get(); }
		ID3D11ShaderResourceView* NearLayer() const { return _near->srv.get(); }
		ID3D11ShaderResourceView* FarLayer() const { return _far->srv.get(); }
		ID3D11ShaderResourceView* Output() const { return _output->srv.get(); }
		ID3D11ShaderResourceView* Draw(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_scene,
			const Settings& a_settings, const CameraOptics& a_camera, ID3D11ShaderResourceView* a_focus, UINT a_width, UINT a_height);

	private:
		void UpdateSamples(int bladeCount, float bladeRoundness);
		void Resize(UINT a_width, UINT a_height, bool a_adaptive, bool a_smooth);

		// DoFCB in the shared dof.cs.hlsl. The focus history stores kilometres.
		struct Constants
		{
			float transition;
			std::array<float, 2> coord;
			float distance;
			float focalLength, fNumber, farBlur, nearBlur;
			float quality, compensation, busy, boost;
			float smoothing;
			UINT shape;
			float rotation, petzval;
			UINT autofocus;
			float maxNear, maxFar;
			UINT dilation;
			UINT tileWidth, tileHeight, halfWidth, halfHeight;
			UINT mode;
			float customRadius, radius, reach;
			UINT blades;
			float roundness, area, sensor;
		};
		static_assert(sizeof(Constants) == 128 && offsetof(Constants, mode) == 96);
		buffer::CachedConstantBuffer<Constants> _constants;
		static constexpr UINT kSamples = 120;
		buffer::StructuredBuffer _samples{ buffer::StructuredBufferDesc<DirectX::XMFLOAT4>(kSamples, false, true), kSamples };
		winrt::com_ptr<ID3D11SamplerState> _mirror;
		BokehMask _mask;
		int _blades{};
		float _roundness{}, _area{}, _radius{};
		using Shader = winrt::com_ptr<ID3D11ComputeShader>;
		Shader _circle, _down, _legacyDown, _reduce, _reduceColor, _flatten, _horizontal, _vertical;
		Shader _farBlur, _nearBlur, _postfilter, _combine, _smooth, _finish;
		std::array<Shader, 2> _farGather, _nearGather;

		using Texture = std::unique_ptr<buffer::Texture2D>;
		Texture _fullCoC, _halfCoC, _pre, _tile, _temp, _dilated;
		Texture _far, _near, _filtered, _output, _combined, _smoothed;
		std::array<Texture, 3> _colors, _circles;
	};
}
