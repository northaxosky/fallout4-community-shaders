#pragma once

#include <d3d11_4.h>

#include <winrt/base.h>

namespace cs::render::raytracing
{
	// Merges a traced image into the game's scene color through a feature's compute shader.
	// The shader includes FO4/Raytracing/SceneComposite.hlsli.
	class SceneComposite
	{
	public:
		void Create(ID3D11Device* a_device);
		// Render thread; false until the scene color target exists.
		[[nodiscard]] bool EnsureTarget();
		// Trace extent and the deferred composite's fog; fog stays off without this frame's camera.
		void UpdateConstants(ID3D11DeviceContext* a_context);
		[[nodiscard]] ID3D11Buffer* Constants() const noexcept { return _constants.get(); }
		// Runs after UpdateConstants and replaces the scene color with the shader's output.
		// a_depth is world projection clip depth. Throws once the scene color changed size.
		void Run(ID3D11DeviceContext* a_context, ID3D11ComputeShader* a_shader, ID3D11ShaderResourceView* a_traced, ID3D11ShaderResourceView* a_depth);

	private:
		// The shader writes here; the result is then copied over the scene color target.
		winrt::com_ptr<ID3D11Texture2D> _texture;
		winrt::com_ptr<ID3D11UnorderedAccessView> _uav;
		winrt::com_ptr<ID3D11Buffer> _constants;
		winrt::com_ptr<ID3DDeviceContextState> _passState;
	};
}
