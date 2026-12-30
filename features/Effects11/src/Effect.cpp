#include "Effect.h"

#include <DirectXTex.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <string_view>

namespace cs::features::effects11
{
	bool Effect::LoadFXFile(ID3D11Device* a_device, std::span<const std::uint8_t> a_source, std::string& a_error, Stage a_stage)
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
		const bool post = a_stage == Stage::kPost;
		const auto layoutError = post ? "Expected one post-pass technique with one pixel pass." :
		                                "Expected one default technique and optionally ORIGINALPOSTPROCESS, each with one pixel pass.";
		a_error = layoutError;
		winrt::com_ptr<ID3DX11Effect> effect;
		if (FAILED(D3DX11CreateEffectFromMemory(code->GetBufferPointer(), code->GetBufferSize(), 0, a_device, effect.put())))
			return false;

		D3DX11_EFFECT_DESC desc{};
		if (FAILED(effect->GetDesc(&desc)) || !desc.Techniques || desc.Techniques > (post ? 1u : 2u))
			return false;

		Technique custom, original;
		for (UINT i = 0; i < desc.Techniques; ++i) {
			a_error = layoutError;
			auto* selected = effect->GetTechniqueByIndex(i);
			D3DX11_TECHNIQUE_DESC technique{};
			if (!selected->IsValid() || FAILED(selected->GetDesc(&technique)) || technique.Passes != 1)
				return false;
			const bool useOriginal = !post && technique.Name && std::string_view(technique.Name) == "ORIGINALPOSTPROCESS";
			auto& output = useOriginal ? original : custom;
			if (output.pass || !ReadTechnique(effect.get(), selected->GetPassByIndex(0), output, a_error, a_stage))
				return false;
		}

		// A single technique keeps its role as the default, whatever its name.
		if (!custom.pass)
			custom = original;
		if (!custom.textures[0] && !(post && custom.textures[1])) {
			a_error = post ? "The post-pass must read TextureColor or TextureOriginal." : "The default technique must read TextureColor.";
			return false;
		}

		_effect = std::move(effect);
		_custom = custom;
		_original = original;
		a_error.clear();
		return true;
	}

	bool Effect::ReadTechnique(ID3DX11Effect* a_effect, ID3DX11EffectPass* a_pass, Technique& a_result, std::string& a_error, Stage a_stage)
	{
		D3DX11_STATE_BLOCK_MASK mask{};
		if (!a_pass->IsValid() || FAILED(a_pass->ComputeStateBlockMask(&mask)) || !mask.PS ||
			mask.VS || mask.CS || mask.DS || mask.HS || mask.GS || mask.OMRenderTargets ||
			mask.RSRasterizerState || mask.OMBlendState || mask.OMDepthStencilState)
			return false;

		// FO4 supplies a fullscreen triangle and one colour target.
		a_error = "Expected SV_Position and one float4 SV_Target0.";
		D3DX11_PASS_SHADER_DESC shader{};
		D3DX11_EFFECT_SHADER_DESC pixel{};
		winrt::com_ptr<ID3D11ShaderReflection> reflection;
		if (FAILED(a_pass->GetPixelShaderDesc(&shader)) || !shader.pShaderVariable ||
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

		constexpr std::array sceneInputs{ "TextureColor", "TextureBloom", "TextureAdaptation" };
		constexpr std::array postInputs{ "TextureColor", "TextureOriginal" };
		std::span<const char* const> names = sceneInputs;
		a_error = "Use TextureColor, TextureBloom, TextureAdaptation or TextureDepth as float Texture2D inputs.";
		if (a_stage == Stage::kPost) {
			names = postInputs;
			a_error = "Use TextureColor, TextureOriginal or TextureDepth as float Texture2D inputs for the post-pass.";
		}
		for (UINT i = 0; i < ps.BoundResources; ++i) {
			D3D11_SHADER_INPUT_BIND_DESC binding{};
			if (FAILED(reflection->GetResourceBindingDesc(i, &binding)) || binding.Type != D3D_SIT_TEXTURE ||
				binding.Dimension != D3D_SRV_DIMENSION_TEXTURE2D || binding.BindCount != 1 ||
				binding.ReturnType != D3D_RETURN_TYPE_FLOAT)
				return false;
			auto* variable = a_effect->GetVariableByName(binding.Name)->AsShaderResource();
			if (!variable->IsValid())
				return false;
			const std::string_view name(binding.Name);
			if (name == "TextureDepth") {
				a_result.depth = variable;
				continue;
			}
			const auto it = std::ranges::find(names, name);
			if (it == names.end())
				return false;
			a_result.textures[it - names.begin()] = variable;
		}
		a_result.pass = a_pass;
		return true;
	}

	Inputs Effect::Technique::ReadInputs(ID3D11DeviceContext* a_context, bool a_og, bool a_scaled, ID3D11Resource* a_output, ID3D11Resource* a_postOutput) const
	{
		// The game renders bloom into a subrectangle at reduced resolution.
		if (!pass || (a_scaled && textures[1]))
			return {};

		Inputs inputs;
		for (UINT i = 0; i < textures.size(); ++i) {
			if (i != 0 && !textures[i])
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
			if (resource.get() == a_output || resource.get() == a_postOutput)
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

	bool Effect::Technique::Draw(ID3D11DeviceContext* a_context, const Inputs& a_inputs, ID3D11ShaderResourceView* a_depth) const
	{
		if (!pass || !a_inputs.size.IsValid() || (depth && !a_depth))
			return false;
		auto bind = [&](bool a_active) {
			bool valid = !depth || SUCCEEDED(depth->SetResource(a_active ? a_depth : nullptr));
			for (size_t i = 0; i < textures.size(); ++i)
				if (textures[i] && FAILED(textures[i]->SetResource(a_active ? a_inputs.views[i].get() : nullptr)))
					valid = false;
			return valid;
		};
		const bool ready = bind(true) && SUCCEEDED(pass->Apply(0, a_context));
		if (ready)
			a_context->Draw(3, 0);
		// The effect survives a resize, the engine's views must not.
		return bind(false) && ready;
	}
}
