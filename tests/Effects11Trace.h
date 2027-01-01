#pragma once

// Optional standalone replay proof. Match the FX bytecode to the shader
// actually bound at draw time, then read the used slots and GPU constants.
struct DrawTrace
{
	using Json = nlohmann::json;
	ID3D11DeviceContext* context = GetWorld().context.get();
	std::exception_ptr error;
	std::string label;
	std::string currentFile;
	ID3DX11EffectPass* vertexPass = nullptr;
	ID3DX11EffectPass* pixelPass = nullptr;
	std::map<std::string, UINT> indices;
	Json draws = Json::array();
	std::vector<winrt::com_ptr<ID3D11Query>> queries;

	// Keep references for the duration of one traced frame so a later resource
	// cannot reuse a released pointer and appear to be the same texture.
	std::vector<winrt::com_ptr<ID3D11Resource>> surfaces;
	Json Surface(ID3D11View* a_view)
	{
		if (!a_view)
			return { 0, 0, 0 };
		winrt::com_ptr<ID3D11Resource> resource;
		a_view->GetResource(resource.put());
		const auto it = std::ranges::find(surfaces, resource);
		const auto index = 1 + std::distance(surfaces.begin(), it);
		if (it == surfaces.end())
			surfaces.push_back(resource);
		D3D11_TEXTURE2D_DESC desc{};
		resource.as<ID3D11Texture2D>()->GetDesc(&desc);
		return { index, desc.Width, desc.Height };
	}

	void Constants(ID3D11Buffer* a_buffer, ID3D11ShaderReflectionConstantBuffer* a_reflection, Json& a_values)
	{
		D3D11_BUFFER_DESC desc{};
		a_buffer->GetDesc(&desc);
		desc.BindFlags = desc.MiscFlags = 0;
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		winrt::com_ptr<ID3D11Buffer> readback;
		winrt::check_hresult(GetWorld().device->CreateBuffer(&desc, nullptr, readback.put()));
		context->CopyResource(readback.get(), a_buffer);
		D3D11_MAPPED_SUBRESOURCE data{};
		winrt::check_hresult(context->Map(readback.get(), 0, D3D11_MAP_READ, 0, &data));
		const REX::TScopeExit unmap{ [&] { context->Unmap(readback.get(), 0); } };
		D3D11_SHADER_BUFFER_DESC block{};
		winrt::check_hresult(a_reflection->GetDesc(&block));
		for (UINT i = 0; i < block.Variables; ++i) {
			const auto variable = a_reflection->GetVariableByIndex(i);
			D3D11_SHADER_VARIABLE_DESC item{};
			D3D11_SHADER_TYPE_DESC type{};
			winrt::check_hresult(variable->GetDesc(&item));
			if (!(item.uFlags & D3D_SVF_USED))
				continue;
			winrt::check_hresult(variable->GetType()->GetDesc(&type));
			if (item.StartOffset > desc.ByteWidth || item.Size > desc.ByteWidth - item.StartOffset)
				throw std::runtime_error("FX constant outside the bound buffer.");
			auto& values = a_values[item.Name];
			values = Json::array();
			// UI scalars and vectors. Leave arrays, matrices and structures to channel-specific tests.
			if (type.Elements || (type.Class != D3D_SVC_SCALAR && type.Class != D3D_SVC_VECTOR))
				continue;
			for (UINT at = 0; at + 4 <= item.Size; at += 4) {
				uint32_t bits = 0;
				std::memcpy(&bits, static_cast<const std::byte*>(data.pData) + item.StartOffset + at, 4);
				if (type.Type == D3D_SVT_FLOAT)
					values.push_back(std::bit_cast<float>(bits));
				else if (type.Type == D3D_SVT_BOOL)
					values.push_back(bits != 0);
				else if (type.Type == D3D_SVT_INT)
					values.push_back(std::bit_cast<int32_t>(bits));
				else
					values.push_back(bits);
			}
		}
	}

	void Inspect(ID3DX11EffectPass* a_pass, bool a_pixel, Json& a_stage)
	{
		D3DX11_PASS_SHADER_DESC stage{};
		winrt::check_hresult(a_pixel ? a_pass->GetPixelShaderDesc(&stage) : a_pass->GetVertexShaderDesc(&stage));
		auto* shader = stage.pShaderVariable;
		if (!shader || !shader->IsValid())
			throw std::runtime_error("Expected an explicit shader in the recorded pass.");
		if (a_pixel) {
			winrt::com_ptr<ID3D11PixelShader> expected, actual;
			winrt::check_hresult(shader->GetPixelShader(stage.ShaderIndex, expected.put()));
			context->PSGetShader(actual.put(), nullptr, nullptr);
			if (!expected || actual != expected)
				throw std::runtime_error("Wrong pixel shader.");
		} else {
			winrt::com_ptr<ID3D11VertexShader> expected, actual;
			winrt::check_hresult(shader->GetVertexShader(stage.ShaderIndex, expected.put()));
			context->VSGetShader(actual.put(), nullptr, nullptr);
			if (!expected || actual != expected)
				throw std::runtime_error("Wrong vertex shader.");
		}

		D3DX11_EFFECT_SHADER_DESC code{};
		winrt::check_hresult(shader->GetShaderDesc(stage.ShaderIndex, &code));
		winrt::com_ptr<ID3D11ShaderReflection> reflection;
		winrt::check_hresult(D3DReflect(code.pBytecode, code.BytecodeLength, IID_PPV_ARGS(reflection.put())));
		D3D11_SHADER_DESC desc{};
		winrt::check_hresult(reflection->GetDesc(&desc));
		a_stage = Json::object();
		for (UINT i = 0; i < desc.BoundResources; ++i) {
			D3D11_SHADER_INPUT_BIND_DESC input{};
			winrt::check_hresult(reflection->GetResourceBindingDesc(i, &input));
			const UINT slot = input.BindPoint;
			if (input.Type == D3D_SIT_CBUFFER) {
				winrt::com_ptr<ID3D11Buffer> cb;
				if (a_pixel)
					context->PSGetConstantBuffers(slot, 1, cb.put());
				else
					context->VSGetConstantBuffers(slot, 1, cb.put());
				if (!cb)
					throw std::runtime_error("Missing FX constant buffer.");
				Constants(cb.get(), reflection->GetConstantBufferByName(input.Name), a_stage["values"]);
			} else if (input.Type == D3D_SIT_TEXTURE) {
				winrt::com_ptr<ID3D11ShaderResourceView> srv;
				if (a_pixel)
					context->PSGetShaderResources(slot, 1, srv.put());
				else
					context->VSGetShaderResources(slot, 1, srv.put());
				D3D11_SHADER_RESOURCE_VIEW_DESC view{};
				if (srv)
					srv->GetDesc(&view);
				a_stage["textures"][input.Name] = { slot, static_cast<unsigned>(view.Format) };
				a_stage["resources"][input.Name] = Surface(srv.get());
			} else if (input.Type == D3D_SIT_SAMPLER) {
				winrt::com_ptr<ID3D11SamplerState> sampler;
				if (a_pixel)
					context->PSGetSamplers(slot, 1, sampler.put());
				else
					context->VSGetSamplers(slot, 1, sampler.put());
				if (!sampler)
					throw std::runtime_error("Missing FX sampler.");
				a_stage["samplers"][input.Name] = slot;
				D3D11_SAMPLER_DESC state{};
				sampler->GetDesc(&state);
				a_stage["sampling"][input.Name] = { static_cast<unsigned>(state.Filter),
					static_cast<unsigned>(state.AddressU), static_cast<unsigned>(state.AddressV), static_cast<unsigned>(state.AddressW) };
			} else {
				throw std::runtime_error("Unrecognised FX binding.");
			}
		}
	}

	void Observe(std::string_view a_name) noexcept
	{
		if (error)
			return;
		try {
			if (!a_name.empty()) {
				label = a_name.substr(std::string_view("Effects11::").size());
				const D3D11_QUERY_DESC desc{ D3D11_QUERY_PIPELINE_STATISTICS, 0 };
				winrt::check_hresult(GetWorld().device->CreateQuery(&desc, queries.emplace_back().put()));
				context->Begin(queries.back().get());
				return;
			}
			context->End(queries.back().get());
			const auto key = label.substr(0, label.rfind(" Pass "));
			const auto split = key.find("::");
			const auto file = key.substr(0, split);
			const auto technique = key.substr(split + 2);
			const auto stages = EffectManager::GetSingleton().AllEffects();
			const auto it = std::ranges::find(stages, file, &Effect::GetName);
			if (it == stages.end())
				throw std::runtime_error("Unknown FX file in draw.");
			const UINT index = indices[key]++;
			auto* pass = (*it)->GetEffect()->GetTechniqueByName(technique.c_str())->GetPassByIndex(index);
			if (!pass || !pass->IsValid())
				throw std::runtime_error("Unknown FX pass.");
			D3D11_VIEWPORT viewport{};
			UINT count = 1;
			context->RSGetViewports(&count, &viewport);
			Json draw{ { "stage", file }, { "technique", technique }, { "pass", index }, { "size", { viewport.Width, viewport.Height } } };
			if (currentFile != file) {
				currentFile = file;
				vertexPass = pixelPass = nullptr;
			}
			D3DX11_STATE_BLOCK_MASK mask{};
			winrt::check_hresult(pass->ComputeStateBlockMask(&mask));
			if (mask.VS)
				vertexPass = pass;
			if (mask.PS)
				pixelPass = pass;
			if (!vertexPass || !pixelPass)
				throw std::runtime_error("No shader to inherit in the current FX file.");
			Inspect(vertexPass, false, draw["vs"]);
			Inspect(pixelPass, true, draw["ps"]);
			winrt::com_ptr<ID3D11RenderTargetView> output;
			context->OMGetRenderTargets(1, output.put(), nullptr);
			if (!output)
				throw std::runtime_error("Missing FX target.");
			D3D11_RENDER_TARGET_VIEW_DESC view{};
			output->GetDesc(&view);
			draw["target"] = Surface(output.get());
			draw["format"] = static_cast<unsigned>(view.Format);
			draws.push_back(std::move(draw));
		} catch (...) {
			error = std::current_exception();
		}
	}

	void Save() const
	{
		if (error) {
			std::cerr << "Trace stopped at " << label << '\n';
			std::rethrow_exception(error);
		}
		if (draws.empty() || draws.size() != queries.size())
			throw std::runtime_error("Incomplete FX trace.");
		for (const auto& query : queries) {
			D3D11_QUERY_DATA_PIPELINE_STATISTICS stats{};
			if (context->GetData(query.get(), &stats, sizeof(stats), 0) != S_OK || stats.IAPrimitives != 2 || !stats.PSInvocations)
				throw std::runtime_error("Missing fullscreen draw in FX trace.");
		}
		Write(renderFolder / "draws.json", draws.dump());
	}
};
