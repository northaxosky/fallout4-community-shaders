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
		enum class Stage
		{
			kCinematic,
			kPost
		};

		struct Technique
		{
			ID3DX11EffectPass* pass = nullptr;
			std::array<ID3DX11EffectShaderResourceVariable*, 3> textures{};
			ID3DX11EffectShaderResourceVariable* depth = nullptr;

			[[nodiscard]] Inputs ReadInputs(ID3D11DeviceContext* a_context, bool a_og, bool a_scaled, ID3D11Resource* a_output, ID3D11Resource* a_postOutput = nullptr) const;
			[[nodiscard]] bool Draw(ID3D11DeviceContext* a_context, const Inputs& a_inputs, ID3D11ShaderResourceView* a_depth) const;
		};

		bool LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error, Stage a_stage = Stage::kCinematic);
		[[nodiscard]] const Technique& Select(bool a_original) const noexcept { return a_original ? _original : _custom; }

	private:
		static bool ReadTechnique(ID3DX11Effect* a_effect, ID3DX11EffectPass* a_pass, Technique& a_result, std::string& a_error, Stage a_stage);

		winrt::com_ptr<ID3DX11Effect> _effect;
		Technique _custom;
		Technique _original;
	};
}
