#pragma once

#include "Render/Extent.h"

#include <Effects11/d3dx11effect.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <array>
#include <span>
#include <string>

namespace cs::features::effects11
{
	struct Inputs
	{
		render::Extent size;
		std::array<winrt::com_ptr<ID3D11ShaderResourceView>, 3> views;
	};

	class Effect
	{
	public:
		// Publish the new pass only once its entire interface has been checked.
		bool LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error);
		[[nodiscard]] Inputs ReadInputs(ID3D11DeviceContext* a_context, bool a_og, bool a_scaled, ID3D11Resource* a_output) const;
		[[nodiscard]] bool Draw(ID3D11DeviceContext* a_context, const Inputs& a_inputs) const;
		[[nodiscard]] bool Ready() const noexcept { return _pass != nullptr; }

	private:
		winrt::com_ptr<ID3DX11Effect> _effect;
		ID3DX11EffectPass* _pass = nullptr;
		std::array<ID3DX11EffectShaderResourceVariable*, 3> _textures{};
	};
}
