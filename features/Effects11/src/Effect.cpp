#include "Effect.h"

#include <DirectXTex.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <string_view>

namespace cs::features::effects11
{
	bool Effect::LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error)
	{
		winrt::com_ptr<ID3DBlob> code, errors;
		a_error = "Empty effect.";
		if (a_source.empty())
			return false;
		if (FAILED(D3DCompile(a_source.data(), a_source.size(), nullptr, nullptr, nullptr, nullptr,
				"fx_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.put(), errors.put()))) {
			a_error = errors ? static_cast<const char*>(errors->GetBufferPointer()) : "FX compilation failed.";
			return false;
		}
		a_error = "Expected one technique with one pixel pass.";
		winrt::com_ptr<ID3DX11Effect> effect;
		if (FAILED(D3DX11CreateEffectFromMemory(code->GetBufferPointer(), code->GetBufferSize(), 0, a_device, effect.put())))
			return false;

		D3DX11_EFFECT_DESC desc{};
		D3DX11_TECHNIQUE_DESC technique{};
		auto* selected = effect->GetTechniqueByIndex(0);
		if (FAILED(effect->GetDesc(&desc)) || desc.Techniques != 1 || !selected->IsValid() ||
			FAILED(selected->GetDesc(&technique)) || technique.Passes != 1)
			return false;
		auto* pass = selected->GetPassByIndex(0);
		D3DX11_STATE_BLOCK_MASK mask{};
		if (!pass->IsValid() || FAILED(pass->ComputeStateBlockMask(&mask)) || !mask.PS ||
			mask.VS || mask.CS || mask.DS || mask.HS || mask.GS || mask.OMRenderTargets ||
			mask.RSRasterizerState || mask.OMBlendState || mask.OMDepthStencilState)
			return false;

		// FO4 supplies a fullscreen triangle and one colour target.
		a_error = "Expected SV_Position and one float4 SV_Target0.";
		D3DX11_PASS_SHADER_DESC shader{};
		D3DX11_EFFECT_SHADER_DESC pixel{};
		winrt::com_ptr<ID3D11ShaderReflection> reflection;
		if (FAILED(pass->GetPixelShaderDesc(&shader)) || !shader.pShaderVariable ||
			FAILED(shader.pShaderVariable->GetShaderDesc(shader.ShaderIndex, &pixel)) || !pixel.pBytecode ||
			FAILED(D3DReflect(pixel.pBytecode, pixel.BytecodeLength, IID_PPV_ARGS(reflection.put()))))
			return false;
		D3D11_SHADER_DESC ps{};
		D3D11_SIGNATURE_PARAMETER_DESC output{};
		if (FAILED(reflection->GetDesc(&ps)) || ps.OutputParameters != 1 ||
			FAILED(reflection->GetOutputParameterDesc(0, &output)) ||
			output.SystemValueType != D3D_NAME_TARGET || output.SemanticIndex != 0 || output.Mask != 15 ||
			output.ComponentType != D3D_REGISTER_COMPONENT_FLOAT32)
			return false;
		for (UINT i = 0; i < ps.InputParameters; ++i) {
			D3D11_SIGNATURE_PARAMETER_DESC input{};
			if (FAILED(reflection->GetInputParameterDesc(i, &input)) || input.SystemValueType != D3D_NAME_POSITION ||
				input.SemanticIndex != 0 || input.ComponentType != D3D_REGISTER_COMPONENT_FLOAT32)
				return false;
		}

		a_error = "Use TextureColor and optionally TextureBloom and TextureAdaptation as float Texture2D inputs.";
		decltype(_textures) textures{};
		constexpr std::array names{ "TextureColor", "TextureBloom", "TextureAdaptation" };
		for (UINT i = 0; i < ps.BoundResources; ++i) {
			D3D11_SHADER_INPUT_BIND_DESC binding{};
			if (FAILED(reflection->GetResourceBindingDesc(i, &binding)) || binding.Type != D3D_SIT_TEXTURE ||
				binding.Dimension != D3D_SRV_DIMENSION_TEXTURE2D || binding.BindCount != 1 ||
				binding.ReturnType != D3D_RETURN_TYPE_FLOAT)
				return false;
			const auto it = std::ranges::find(names, std::string_view(binding.Name));
			if (it == names.end())
				return false;
			auto* variable = effect->GetVariableByName(*it)->AsShaderResource();
			if (!variable->IsValid())
				return false;
			textures[it - names.begin()] = variable;
		}
		if (!textures[0])
			return false;

		_effect = std::move(effect);
		_pass = pass;
		_textures = textures;
		a_error.clear();
		return true;
	}

	Inputs Effect::ReadInputs(ID3D11DeviceContext* a_context, bool a_og, bool a_scaled, ID3D11Resource* a_output) const
	{
		// The game renders bloom into a subrectangle at reduced resolution.
		if (!_pass || (a_scaled && _textures[1]))
			return {};

		Inputs inputs;
		for (UINT i = 0; i < _textures.size(); ++i) {
			if (!_textures[i])
				continue;
			// FO4: OG swaps scene and bloom. Luminance stays at t2.
			auto& view = inputs.views[i];
			a_context->PSGetShaderResources(a_og && i < 2 ? 1 - i : i, 1, view.put());
			if (!view)
				return {};
			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			view->GetDesc(&desc);
			const auto type = DirectX::FormatDataType(desc.Format);
			if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || desc.Texture2D.MostDetailedMip != 0 ||
				(type != DirectX::FORMAT_TYPE_FLOAT && type != DirectX::FORMAT_TYPE_UNORM && type != DirectX::FORMAT_TYPE_SNORM))
				return {};
			winrt::com_ptr<ID3D11Resource> resource;
			view->GetResource(resource.put());
			if (resource.get() == a_output)
				return {};
			if (i == 0) {
				D3D11_TEXTURE2D_DESC scene{};
				const auto texture = resource.try_as<ID3D11Texture2D>();
				if (!texture)
					return {};
				texture->GetDesc(&scene);
				if (scene.SampleDesc.Count != 1)
					return {};
				inputs.size = { scene.Width, scene.Height };
			}
		}
		return inputs;
	}

	bool Effect::Draw(ID3D11DeviceContext* a_context, const Inputs& a_inputs) const
	{
		if (!_pass || !a_inputs.size.IsValid())
			return false;
		auto bind = [&](bool a_active) {
			bool valid = true;
			for (size_t i = 0; i < _textures.size(); ++i)
				if (_textures[i] && FAILED(_textures[i]->SetResource(a_active ? a_inputs.views[i].get() : nullptr)))
					valid = false;
			return valid;
		};
		const bool ready = bind(true) && SUCCEEDED(_pass->Apply(0, a_context));
		if (ready)
			a_context->Draw(3, 0);
		// The effect survives a resize, the engine's views must not.
		return bind(false) && ready;
	}
}
