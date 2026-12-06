#pragma once

#include <d3d11.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include <span>

namespace cs::render::hdr
{
	// Display state the HDR Display feature publishes for the presenter.
	struct OutputSettings
	{
		bool enabled = false;
		// Windows HDR is on now; off means scRGB white is 1.0, not paper white.
		bool windowsHdr = true;
		float paperWhite = 203.0f;
		float peakNits = 1000.0f;
		// The interface brightness the scene was pre-scaled by; 1 when it was not.
		float uiBrightness = 1.0f;

		// The pre-scaled scene sits below the interface, so white lifts with it.
		[[nodiscard]] float FrameWhite() const noexcept { return paperWhite * uiBrightness; }
	};

	// The container stays HDR-capable when disabled; only the color space changes.
	[[nodiscard]] constexpr DXGI_COLOR_SPACE_TYPE ColorSpace(const OutputSettings& a_settings) noexcept
	{
		return a_settings.enabled ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
	}

	// Encodes the gamma 2.2 scene, where 1.0 is paper white, for the container.
	class Compose
	{
	public:
		// Compiles the compose shaders on the device; false if any cannot.
		[[nodiscard]] bool Initialize(ID3D11Device& a_device);
		void Reset() noexcept;
		[[nodiscard]] bool IsReady() const noexcept { return _shader && _constants; }

		void Dispatch(ID3D11DeviceContext& a_context, ID3D11ShaderResourceView& a_frame,
			ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height, const OutputSettings& a_settings);

		// Re-encodes the composed signal as linear scRGB for an fp16 chain.
		void ConvertToScRgb(ID3D11DeviceContext& a_context, ID3D11ShaderResourceView& a_signal,
			ID3D11UnorderedAccessView& a_output, UINT a_width, UINT a_height, const OutputSettings& a_settings);

	private:
		[[nodiscard]] bool UpdateConstants(ID3D11DeviceContext& a_context, const OutputSettings& a_settings);
		void Run(ID3D11DeviceContext& a_context, ID3D11ComputeShader& a_shader,
			std::span<ID3D11ShaderResourceView* const> a_inputs, ID3D11UnorderedAccessView& a_output,
			UINT a_width, UINT a_height);

		winrt::com_ptr<ID3D11ComputeShader> _shader;
		winrt::com_ptr<ID3D11ComputeShader> _toScRgb;
		winrt::com_ptr<ID3D11Buffer> _constants;
	};
}
