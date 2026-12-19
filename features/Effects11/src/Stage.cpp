#include "Host.h"
#include "Preprocess.h"
#include "Utils/Bitmap.h"

#include <DirectXTex.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <list>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace cs::features::effects
{
	namespace
	{
		// The Extender API accepts a slot, never a path. Match the slots in the pinned
		// Effects11 host and reject other roots before asking it to open any files.
		std::uint32_t ExtenderSlot(std::string_view a_file)
		{
			static constexpr std::string_view slots[]{
				"", "", "enbdepthoffield.fx", "enbbloom.fx", "enblens.fx",
				"enbadaptation.fx", "enbeffect.fx", "enbeffectpostpass.fx"
			};
			const auto slot = std::ranges::find(slots, a_file);
			return slot == std::end(slots) ? 0 : static_cast<std::uint32_t>(slot - slots);
		}

		winrt::com_ptr<ID3DBlob> CompileExtender(const std::filesystem::path& a_path, std::uint32_t a_slot, bool a_encrypted)
		{
			const auto file = a_path.filename().string();
			const auto label = a_encrypted ? file + " requires the encrypted effect compiler." : file + " requests ENB Extender.";
			if (!a_slot)
				throw std::runtime_error(label + " No known compiler slot for this file.");
			std::error_code ec;
			if (!std::filesystem::equivalent(a_path.parent_path(), "enbseries", ec))
				throw std::runtime_error(label + " ENBExt_Compile only reads the game folder's enbseries directory.");
			using Compile = HRESULT (*)(std::uint32_t, ID3DBlob**, ID3DBlob**);
			const auto module = GetModuleHandleW(L"KiENBExtender.dll");
			const auto compile = module ? reinterpret_cast<Compile>(GetProcAddress(module, "ENBExt_Compile")) : nullptr;
			if (!compile)
				throw std::runtime_error(label + " A loaded KiENBExtender.dll with ENBExt_Compile is required.");

			winrt::com_ptr<ID3DBlob> code, errors;
			const HRESULT hr = compile(a_slot, code.put(), errors.put());
			if (FAILED(hr) || !code || !code->GetBufferSize()) {
				std::string reason;
				if (errors && errors->GetBufferSize()) {
					const auto* message = static_cast<const char*>(errors->GetBufferPointer());
					reason.assign(message, strnlen(message, errors->GetBufferSize()));
				}
				throw std::runtime_error(std::format("{} ENBExt_Compile returned no usable code ({:#x}). {}", label, static_cast<unsigned>(hr), reason));
			}
			return code;
		}

		// The compiler profile and flags are fixed. Compare the full preprocessed
		// input so changes to includes and UI defines invalidate the bytecode.
		// Effects, resources and editable variables stay local to each host.
		struct EffectCache
		{
			struct Entry
			{
				std::string source;
				winrt::com_ptr<ID3DBlob> code;
				std::size_t Size() const { return source.size() + code->GetBufferSize(); }
			};

			winrt::com_ptr<ID3DBlob> Find(std::string_view a_source)
			{
				std::scoped_lock lock(mutex);
				auto it = std::ranges::find(entries, a_source, &Entry::source);
				if (it == entries.end())
					return {};
				entries.splice(entries.begin(), entries, it);
				return it->code;
			}

			void Store(const std::string& a_source, const winrt::com_ptr<ID3DBlob>& a_code)
			{
				constexpr std::size_t budget = 16 * 1024 * 1024;
				const auto size = a_source.size() + a_code->GetBufferSize();
				if (size > budget)
					return;
				std::scoped_lock lock(mutex);
				if (std::ranges::find(entries, a_source, &Entry::source) != entries.end())
					return;
				while (used + size > budget || entries.size() >= 32) {
					used -= entries.back().Size();
					entries.pop_back();
				}
				entries.push_front({ a_source, a_code });
				used += size;
			}

			std::mutex mutex;
			std::list<Entry> entries;
			std::size_t used = 0;
		};

		template <class T>
		ID3DX11EffectVariable* FindAnnotation(T* a_object, const char* a_name)
		{
			auto* result = a_object->GetAnnotationByName(a_name);
			if (result->IsValid())
				return result;
			using Desc = std::conditional_t<std::is_same_v<T, ID3DX11EffectVariable>, D3DX11_EFFECT_VARIABLE_DESC,
				std::conditional_t<std::is_same_v<T, ID3DX11EffectGroup>, D3DX11_GROUP_DESC, D3DX11_TECHNIQUE_DESC>>;
			Desc desc{};
			CheckResult(a_object->GetDesc(&desc));
			for (UINT i = 0; i < desc.Annotations; ++i) {
				auto* item = a_object->GetAnnotationByIndex(i);
				D3DX11_EFFECT_VARIABLE_DESC info{};
				CheckResult(item->GetDesc(&info));
				if (info.Name && _stricmp(info.Name, a_name) == 0)
					return item;
			}
			return result;
		}

		template <class T>
		std::string Annotation(T* a_object, const char* a_name)
		{
			const char* value = nullptr;
			auto* annotation = FindAnnotation(a_object, a_name);
			if (annotation->IsValid() && SUCCEEDED(annotation->AsString()->GetString(&value)) && value) {
				std::string text(value);
				text.erase(text.find_last_not_of(" \t") + 1);
				text.erase(0, text.find_first_not_of(" \t"));
				return text;
			}
			bool flag{};
			if (annotation->IsValid() && annotation->AsScalar()->IsValid() && SUCCEEDED(annotation->AsScalar()->GetBool(&flag)))
				return flag ? "true" : "false";
			return {};
		}

		float Limit(ID3DX11EffectVariable* a_var, const char* a_name, float a_default)
		{
			float value{};
			auto* annotation = FindAnnotation(a_var, a_name);
			return annotation->IsValid() && SUCCEEDED(annotation->AsScalar()->GetFloat(&value)) && std::isfinite(value) ? value : a_default;
		}

		void LoadTexture(ID3D11Device* a_device, ID3DX11EffectVariable* a_var,
			const std::filesystem::path& a_folder, const std::filesystem::path& a_name, std::string& a_warning)
		{
			auto path = a_name.lexically_normal();
			if (path.has_root_path() || *path.begin() == "..")
				throw std::runtime_error("ResourceName must be relative to the preset.");
			path = a_folder / path;
			if (!std::filesystem::exists(path)) {
				if (!a_warning.empty())
					a_warning += " ";
				a_warning += std::format("Missing texture {}. Its shader input is unbound.", a_name.generic_string());
				return;
			}
			// Keep numeric LUT samples, including 16-bit PNGs. DirectXTex expands
			// the packed 24-bit BGR in legacy SMAA tables when it reads the DDS.
			DirectX::ScratchImage image;
			if (_wcsicmp(path.extension().c_str(), L".dds") == 0) {
				const auto hr = DirectX::LoadFromDDSFile(path.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image);
				if (FAILED(hr))
					throw std::runtime_error(std::format("Could not read {} ({:#x})", path.string(), static_cast<unsigned>(hr)));
			} else
				image = util::DecodeBitmap(path);
			winrt::com_ptr<View> view;
			const auto hr = DirectX::CreateShaderResourceView(a_device, image.GetImages(), image.GetImageCount(), image.GetMetadata(), view.put());
			if (FAILED(hr))
				throw std::runtime_error(std::format("Could not load {} ({:#x})", path.string(), static_cast<unsigned>(hr)));
			CheckResult(a_var->AsShaderResource()->SetResource(view.get()));
		}

		bool Truth(const std::string& a_value)
		{
			return Ini::ParseFlag(a_value).value_or(false);
		}

		bool IsControl(const D3DX11_EFFECT_TYPE_DESC& a_type)
		{
			return !a_type.Elements && a_type.Rows == 1 && a_type.Columns >= 1 && a_type.Columns <= 4 &&
			       (a_type.Type == D3D_SVT_FLOAT || (a_type.Columns == 1 && (a_type.Type == D3D_SVT_BOOL || a_type.Type == D3D_SVT_INT)));
		}

		bool UsesComponents(ID3DX11EffectVariable* a_var, const D3DX11_EFFECT_TYPE_DESC& a_type)
		{
			return a_type.Columns > 1 && _stricmp(Annotation(a_var, "UIWidget").c_str(), "color") != 0;
		}

		void UpdateGroup(ID3DX11EffectVariable* a_marker, std::vector<std::string>& a_stack)
		{
			if (Truth(Annotation(a_marker, "UIGroupBegin"))) {
				const char* value = nullptr;
				CheckResult(a_marker->AsString()->GetString(&value));
				const auto group = value && *value ? std::string(value) : Annotation(a_marker, "UIGroup");
				if (!group.empty())
					a_stack.push_back(a_stack.empty() ? group : a_stack.back() + "." + group);
			} else if (!a_stack.empty() && Truth(Annotation(a_marker, "UIGroupEnd"))) {
				a_stack.pop_back();
			}
		}

		// Compiled effects keep the markers and numeric variables in separate lists.
		// Match scoped INI keys in marker order, leaving ambiguous labels alone.
		std::map<std::string, std::string> CompiledGroups(ID3DX11Effect* a_effect, UINT a_count, const Ini& a_ini, const std::map<unsigned, Ini>& a_weather, const std::string& a_file)
		{
			std::vector<std::string> stack, scopes;
			struct Fields
			{
				std::vector<std::string> names;
				UINT components = 0;
			};
			std::map<std::string, Fields> symbols;
			for (UINT i = 0; i < a_count; ++i) {
				auto* var = a_effect->GetVariableByIndex(i);
				if (var->AsString()->IsValid()) {
					UpdateGroup(var, stack);
					if (!stack.empty() && std::ranges::find(scopes, stack.back()) == scopes.end())
						scopes.push_back(stack.back());
					continue;
				}
				const auto name = Annotation(var, "UIName");
				if (name.empty() || Truth(Annotation(var, "UITopLevel")) || !Annotation(var, "UIGroup").empty() ||
					!Annotation(var, "UniqueName").empty())
					continue;
				D3DX11_EFFECT_VARIABLE_DESC desc{};
				CheckResult(var->GetDesc(&desc));
				if (!desc.Name || std::string_view(desc.Name).starts_with("FO4Define_"))
					continue;
				D3DX11_EFFECT_TYPE_DESC type{};
				CheckResult(var->GetType()->GetDesc(&type));
				if (!IsControl(type))
					continue;
				auto& fields = symbols[name];
				fields.names.emplace_back(desc.Name);
				if (UsesComponents(var, type))
					fields.components = std::max(fields.components, type.Columns);
			}

			std::map<std::string, std::string> groups;
			for (const auto& [label, fields] : symbols) {
				const auto holds = [&](const Ini& ini, const std::string& key) {
					return !ini.Get(a_file, key).empty() ||
					       std::ranges::any_of(std::string_view("XYZW", fields.components), [&](char c) { return !ini.Get(a_file, key + c).empty(); });
				};
				const auto anywhere = [&](const std::string& key) {
					return holds(a_ini, key) || std::ranges::any_of(a_weather, [&](const auto& entry) { return holds(entry.second, key); });
				};
				// A group can appear only in weather files. Consult them when the stage's own keys leave the label
				// unresolved. An ungrouped key in any file keeps the control ungrouped, so its value is still read.
				for (const bool weather : { false, true }) {
					if (weather && anywhere(label))
						break;
					std::vector<std::string> matches;
					for (const auto& scope : scopes) {
						const auto key = scope + "." + label;
						if (weather ? anywhere(key) : holds(a_ini, key))
							matches.push_back(scope);
					}
					if (matches.size() != fields.names.size())
						continue;
					for (std::size_t i = 0; i < matches.size(); ++i)
						groups.emplace(fields.names[i], matches[i]);
					break;
				}
			}
			return groups;
		}

		// FX11 reorders globals by type. Use the source order of annotated declarations
		// and read each marker from reflection, even when a macro spans several lines.
		std::map<std::string, std::string> SourceGroups(std::string_view a_source, ID3DX11Effect* a_effect)
		{
			std::map<std::string, std::string> groups;
			std::vector<std::string> stack;
			constexpr std::string_view chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
			constexpr std::string_view spaces = " \t\r\n";
			for (std::size_t i = 0; i < a_source.size(); ++i) {
				if (a_source[i] == '"') {
					while (++i < a_source.size() && a_source[i] != '"')
						if (a_source[i] == '\\')
							++i;
					continue;
				}
				if (a_source[i] != '<' || i == 0)
					continue;
				const auto end = a_source.find_last_not_of(spaces, i - 1);
				if (end == a_source.npos)
					continue;
				const auto begin = a_source.find_last_not_of(chars, end) + 1;
				if (!begin || begin > end)
					continue;
				const auto typeEnd = a_source.find_last_not_of(spaces, begin - 1);
				if (typeEnd == a_source.npos)
					continue;
				const auto typeStart = a_source.find_last_not_of(chars, typeEnd) + 1;
				const auto type = a_source.substr(typeStart, typeEnd - typeStart + 1);
				const std::string name(a_source.substr(begin, end - begin + 1));
				if (type == "string") {
					auto* marker = a_effect->GetVariableByName(name.c_str());
					if (marker->IsValid())
						UpdateGroup(marker, stack);
				} else if (!stack.empty() && (type.starts_with("float") || type == "int" || type == "bool")) {
					groups.emplace(name, stack.back());
				}
			}
			return groups;
		}

		void LoadControl(Stage& a_stage, ID3DX11EffectVariable* a_var, const Ini& a_ini, const std::map<std::string, std::string>& a_groups)
		{
			auto name = Annotation(a_var, "UIName");
			if (name.empty())
				return;
			D3DX11_EFFECT_TYPE_DESC type{};
			CheckResult(a_var->GetType()->GetDesc(&type));
			if (!IsControl(type))
				return;
			D3DX11_EFFECT_VARIABLE_DESC desc{};
			CheckResult(a_var->GetDesc(&desc));
			const std::string symbol = desc.Name ? desc.Name : "";
			const bool define = symbol.starts_with("FO4Define_");
			auto group = Annotation(a_var, "UIGroup");
			if (!define && group.empty() && !Truth(Annotation(a_var, "UITopLevel"))) {
				if (auto it = a_groups.find(symbol); it != a_groups.end())
					group = it->second;
			}
			if (!group.empty())
				name = group + "." + name;
			const auto unique = Annotation(a_var, "UniqueName");
			const auto key = unique.empty() ? name : unique;
			const auto visible = Annotation(a_var, "UIVisible");
			const bool hidden = Truth(Annotation(a_var, "UIHidden")) || (!visible.empty() && !Truth(visible));
			const bool components = UsesComponents(a_var, type);
			auto& control = a_stage.controls.emplace_back(Control{ a_var, name, key, type.Type, type.Columns,
				Limit(a_var, "UIMin", 0), Limit(a_var, "UIMax", 0), define, hidden,
				Truth(Annotation(a_var, "UIReadOnly")), components, Limit(a_var, "UIStep", 0.01f), {} });
			if (type.Type != D3D_SVT_BOOL && control.low == control.high && FindAnnotation(a_var, "UIMin")->IsValid() &&
				FindAnnotation(a_var, "UIMax")->IsValid())
				control.readOnly = true;
			if (type.Type == D3D_SVT_FLOAT && !define) {
				control.separation = Annotation(a_var, "Separation");
				if (control.separation == "None")
					control.separation.clear();
			}
			std::istringstream options(Annotation(a_var, "UIList"));
			for (std::string item; std::getline(options, item, ',');) {
				item.erase(0, item.find_first_not_of(" \t"));
				item.erase(item.find_last_not_of(" \t") + 1);
				control.options.push_back(item);
			}
			if (define)
				return;
			if (type.Type == D3D_SVT_BOOL) {
				bool initial{};
				CheckResult(a_var->AsScalar()->GetBool(&initial));
				CheckResult(a_var->AsScalar()->SetBool(a_ini.Flag(a_stage.file, key, initial)));
			} else if (type.Type == D3D_SVT_INT) {
				int number{};
				CheckResult(a_var->AsScalar()->GetInt(&number));
				CheckResult(a_var->AsScalar()->SetInt(a_ini.Integer(a_stage.file, key, number)));
			} else {
				Vector numbers{};
				CheckResult(a_var->GetRawValue(numbers.data(), 0, type.Columns * 4));
				numbers = control.Read(a_ini, a_stage.file, numbers);
				CheckResult(a_var->SetRawValue(numbers.data(), 0, type.Columns * 4));
			}
		}

		using SideVariables = std::array<ID3DX11EffectShaderResourceVariable*, std::size(kSideTargets)>;
		using SideMask = std::array<bool, std::size(kSideTargets)>;

		bool ReadInputs(const D3DX11_EFFECT_SHADER_DESC& a_shader, SideMask& a_sides)
		{
			winrt::com_ptr<ID3D11ShaderReflection> reflection;
			CheckResult(D3DReflect(a_shader.pBytecode, a_shader.BytecodeLength, IID_PPV_ARGS(reflection.put())));
			D3D11_SHADER_INPUT_BIND_DESC input{};
			const bool depth = SUCCEEDED(reflection->GetResourceBindingDescByName("TextureDepth", &input));
			D3D11_SHADER_DESC desc{};
			if (!a_shader.IsInline || FAILED(reflection->GetDesc(&desc))) {
				a_sides.fill(true);
				return depth;
			}
			for (UINT i = 0; i < desc.BoundResources; ++i) {
				if (FAILED(reflection->GetResourceBindingDesc(i, &input)) || !input.Name) {
					a_sides.fill(true);
					break;
				}
				const std::string_view name = input.Name;
				if (!name.starts_with("RenderTarget"))
					continue;
				const auto it = std::ranges::find(kSideTargets, name, &TargetSpec::name);
				if (it == std::end(kSideTargets)) {
					a_sides.fill(true);
					break;
				}
				a_sides[it - kSideTargets] = true;
			}
			return depth;
		}

		Draw PrepareDraw(ID3D11Device* a_device, ID3DX11EffectTechnique* a_technique, UINT a_passes, const SideVariables& a_variables)
		{
			Draw draw{};
			draw.technique = a_technique;
			draw.target = Annotation(a_technique, "RenderTarget");
			SideMask sides{};
			for (unsigned i = 0; i < 16; ++i) {
				for (bool inverted : { false, true }) {
					auto key = std::format("{}{}", inverted ? "UIInvBinding" : "UIBinding", i);
					auto name = Annotation(a_technique, key.c_str());
					if (!name.empty())
						draw.bindings.emplace_back(name, inverted);
				}
			}
			for (UINT i = 0; i < a_passes; ++i) {
				auto* pass = a_technique->GetPassByIndex(i);
				D3DX11_PASS_DESC desc{};
				CheckResult(pass->GetDesc(&desc));
				D3DX11_PASS_SHADER_DESC pixel{}, vertex{};
				CheckResult(pass->GetPixelShaderDesc(&pixel));
				CheckResult(pass->GetVertexShaderDesc(&vertex));
				if (!desc.pIAInputSignature || !pixel.pShaderVariable || !pixel.pShaderVariable->IsValid() ||
					!vertex.pShaderVariable || !vertex.pShaderVariable->IsValid())
					throw std::runtime_error("Each effect pass needs a vertex and pixel shader.");
				// Some FO4 adaptation passes use SV_POSITION for both input and output.
				// The same three-component quad supplies an implicit w of one.
				D3DX11_EFFECT_SHADER_DESC shader{};
				CheckResult(vertex.pShaderVariable->GetShaderDesc(vertex.ShaderIndex, &shader));
				D3DX11_EFFECT_SHADER_DESC colour{};
				CheckResult(pixel.pShaderVariable->GetShaderDesc(pixel.ShaderIndex, &colour));
				// A technique applies all its passes with the same resource bindings.
				draw.needsDepth |= ReadInputs(shader, sides);
				draw.needsDepth |= ReadInputs(colour, sides);
				D3DX11_PASS_SHADER_DESC extra{};
				if (FAILED(pass->GetGeometryShaderDesc(&extra)) || (extra.pShaderVariable && extra.pShaderVariable->IsValid()) ||
					FAILED(pass->GetHullShaderDesc(&extra)) || (extra.pShaderVariable && extra.pShaderVariable->IsValid()) ||
					FAILED(pass->GetDomainShaderDesc(&extra)) || (extra.pShaderVariable && extra.pShaderVariable->IsValid()))
					sides.fill(true);
				const char* position = "POSITION";
				for (UINT j = 0; j < shader.NumInputSignatureEntries; ++j) {
					D3D11_SIGNATURE_PARAMETER_DESC input{};
					CheckResult(vertex.pShaderVariable->GetInputSignatureElementDesc(vertex.ShaderIndex, j, &input));
					if (_stricmp(input.SemanticName, "SV_POSITION") == 0)
						position = "SV_POSITION";
				}
				const D3D11_INPUT_ELEMENT_DESC elements[]{
					{ position, 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
					{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }
				};
				winrt::com_ptr<ID3D11InputLayout> layout;
				CheckResult(a_device->CreateInputLayout(elements, 2, desc.pIAInputSignature,
					desc.IAInputSignatureSize, layout.put()));
				draw.layouts.push_back(std::move(layout));
			}
			for (std::size_t i = 0; i < sides.size(); ++i) {
				if (draw.target == kSideTargets[i].name) {
					draw.output = i;
					sides[i] = true;
				}
				if (sides[i] && a_variables[i])
					draw.sideBindings.emplace_back(i, a_variables[i]);
			}
			return draw;
		}
	}

	Stage::Stage(ID3D11Device* a_device, const std::filesystem::path& a_path, const Ini& a_changes, ColorCorrection a_correction,
		const std::map<unsigned, Ini>& a_weather) :
		file(a_path.filename().string())
	{
		Ini ini(a_path.wstring() + L".ini");
		ini.Merge(a_changes);
		// A plain prepass can run locally alongside effects compiled by the Extender.
		const auto slot = ExtenderSlot(file);
		const bool external = slot && a_changes.Flag("Effects11", "UseExtenderCompiler");
		const auto source = external ? std::nullopt : Preprocess(a_path, ini, a_correction, warning);
		static EffectCache cache;
		// The external compiler owns its includes and grafts. A source key cannot describe that state.
		auto code = source ? cache.Find(*source) : CompileExtender(a_path, slot, !external);
		codeReused = source && code != nullptr;
		if (source && !code) {
			winrt::com_ptr<ID3DBlob> errors;
			const auto hr = D3DCompile(source->data(), source->size(), a_path.string().c_str(), nullptr, nullptr, nullptr,
				"fx_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.put(), errors.put());
			if (FAILED(hr))
				throw std::runtime_error(std::format("{} ({:#x}) {}", file, static_cast<unsigned>(hr),
					errors ? static_cast<const char*>(errors->GetBufferPointer()) : "Cannot load effect."));
		}
		CheckResult(D3DX11CreateEffectFromMemory(code->GetBufferPointer(), code->GetBufferSize(), 0, a_device, effect.put(), file.c_str()));
		if (source && !codeReused)
			cache.Store(*source, code);
		D3DX11_EFFECT_DESC desc{};
		CheckResult(effect->GetDesc(&desc));
		const auto groups = source ? SourceGroups(*source, effect.get()) : CompiledGroups(effect.get(), desc.GlobalVariables, ini, a_weather, file);
		for (UINT i = 0; i < desc.GlobalVariables; ++i) {
			auto* var = effect->GetVariableByIndex(i);
			const auto binding = Annotation(var, "ExternBinding");
			if (!binding.empty() && var->AsVector()->IsValid()) {
				constexpr std::string_view columns[]{
					"InvCamRotMatColumn0", "InvCamRotMatColumn1", "InvCamRotMatColumn2",
					"WVPMatColumn0", "WVPMatColumn1", "WVPMatColumn2", "WVPMatColumn3",
					"InvWVPMatColumn0", "InvWVPMatColumn1", "InvWVPMatColumn2", "InvWVPMatColumn3"
				};
				const auto it = std::ranges::find(columns, binding);
				if (it != std::end(columns)) {
					D3DX11_EFFECT_TYPE_DESC type{};
					CheckResult(var->GetType()->GetDesc(&type));
					if (type.Type != D3D_SVT_FLOAT || type.Elements)
						throw std::runtime_error(file + " expects a float vector for " + binding);
					camera.emplace_back(var->AsVector(), static_cast<std::size_t>(it - columns));
					continue;
				}
			}
			const auto resource = Annotation(var, "ResourceName");
			if (!resource.empty())
				LoadTexture(a_device, var, a_path.parent_path(), resource, warning);
			else if (a_correction.palette && var == effect->GetVariableByName("TexturePalette"))
				LoadTexture(a_device, var, a_path.parent_path(), "enbpalette.bmp", warning);
			LoadControl(*this, var, ini, groups);
		}

		SideVariables sideVariables{};
		for (std::size_t i = 0; i < sideVariables.size(); ++i) {
			auto* var = effect->GetVariableByName(kSideTargets[i].name);
			if (var->IsValid())
				sideVariables[i] = var->AsShaderResource();
		}

		std::map<std::string, std::vector<Draw>> sequences;
		std::vector<std::pair<std::string, std::string>> labels;
		std::string first;
		ID3DX11EffectGroup* dropdownGroup = nullptr;
		ID3DX11EffectTechnique* dropdownTechnique = nullptr;
		for (UINT g = 0; g < desc.Groups; ++g) {
			auto* group = effect->GetGroupByIndex(g);
			D3DX11_GROUP_DESC info{};
			CheckResult(group->GetDesc(&info));
			const bool named = info.Name && *info.Name;
			if (named && !dropdownGroup)
				dropdownGroup = group;
			else if (!named && info.Techniques && !dropdownTechnique)
				dropdownTechnique = group->GetTechniqueByIndex(0);
			const auto addChoice = [&](const std::string& key, auto* object) {
				const auto label = Annotation(object, "UIName");
				if (!label.empty()) {
					const auto use = Annotation(object, "UIDefault");
					if (Truth(use))
						selected = labels.size();
					labels.emplace_back(key, label);
				}
			};
			if (named)
				addChoice(info.Name, group);
			for (UINT i = 0; i < info.Techniques; ++i) {
				auto* tech = group->GetTechniqueByIndex(i);
				D3DX11_TECHNIQUE_DESC data{};
				CheckResult(tech->GetDesc(&data));
				if (!data.Passes || !data.Name)
					continue;
				std::string key = named ? info.Name : data.Name;
				if (!named) {
					const auto base = key.substr(0, key.find_last_not_of("0123456789") + 1);
					if (sequences.contains(base))
						key = base;
				}
				const bool focus = file == "enbdepthoffield.fx" && (key == "Aperture" || key == "ReadFocus" || key == "Focus");
				const bool meter = file == "enbadaptation.fx" && key == "Downsample";
				if (!named && (focus || meter)) {
					helpers.emplace(key, PrepareDraw(a_device, tech, data.Passes, sideVariables));
					continue;
				}
				if (!named && !sequences.contains(key))
					addChoice(key, tech);
				if (first.empty())
					first = key;
				const auto& draw = sequences[key].emplace_back(PrepareDraw(a_device, tech, data.Passes, sideVariables));
				if (!draw.target.empty() && !draw.output) {
					if (!warning.empty())
						warning += " ";
					warning += std::format("{} technique {} names unsupported RenderTarget {}. It draws to the regular output.", file, data.Name, draw.target);
				}
			}
		}
		if (first.empty())
			throw std::runtime_error(file + " has no renderable techniques.");
		// A named group owns the selector even if the default group comes first.
		const auto readDropdown = [&](auto* object) {
			const auto label = Annotation(object, "UIDropdownName");
			if (!label.empty())
				techniqueLabel = label;
			showTechniques = Ini::ParseFlag(Annotation(object, "UIDropdownVisible")).value_or(true);
		};
		if (dropdownGroup)
			readDropdown(dropdownGroup);
		else if (dropdownTechnique)
			readDropdown(dropdownTechnique);
		if (labels.empty()) {
			const auto key = sequences.contains("Draw") ? std::string("Draw") : first;
			labels.emplace_back(key, key);
		}
		for (const auto& [key, label] : labels)
			choices.push_back({ label, std::move(sequences.at(key)) });
		const int index = ini.Integer(file, "TECHNIQUE", static_cast<int>(selected + 1));
		selected = static_cast<std::size_t>(std::clamp(index, 1, static_cast<int>(choices.size())) - 1);
	}

	Vector Control::Read(const Ini& a_values, const std::string& a_section, Vector a_default) const
	{
		const auto value = a_values.Get(a_section, key);
		if (value.empty() && !components)
			return a_default;
		std::istringstream input(value);
		auto result = a_default;
		const bool csv = value.find(',') != value.npos;
		for (UINT c = 0; c < columns; ++c) {
			std::string token;
			if (csv)
				std::getline(input, token, ',');
			else
				input >> token;
			float number{};
			std::istringstream component(token);
			if ((component >> number) && std::isfinite(number) && (component >> std::ws).eof())
				result[c] = number;
			if (components)
				result[c] = a_values.Number(a_section, key + "XYZW"[c], result[c]);
		}
		return result;
	}

	void Stage::LoadWeather(const Preset& a_preset)
	{
		constexpr std::string_view periods[]{ "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night", "Interior" };
		for (auto& control : controls) {
			if (control.separation.empty())
				continue;
			CheckResult(control.variable->GetRawValue(control.base.data(), 0, control.columns * 4));
			for (const auto& [group, values] : a_preset.weatherSettings)
				control.weather[group] = control.Read(values, file, control.base);

			D3DX11_EFFECT_VARIABLE_DESC desc{};
			CheckResult(control.variable->GetDesc(&desc));
			const std::string_view symbol = desc.Name ? desc.Name : "";
			const auto label = Annotation(control.variable, "UIName");
			for (std::size_t i = 0; i < std::size(periods); ++i) {
				const auto suffix = periods[i];
				const auto prefix = std::string(suffix) + " - ";
				if (!symbol.ends_with(suffix) || (!label.starts_with(prefix) && !label.starts_with("|- " + prefix)))
					continue;
				const auto base = std::string(symbol.substr(0, symbol.size() - suffix.size()));
				auto* target = effect->GetVariableByName(base.c_str());
				if (!target->IsValid())
					continue;
				D3DX11_EFFECT_TYPE_DESC type{};
				CheckResult(target->GetType()->GetDesc(&type));
				if (type.Type != D3D_SVT_FLOAT || type.Rows != 1 || type.Columns != control.columns || type.Elements)
					continue;
				auto it = std::ranges::find(timeGroups, target, &TimeGroup::target);
				if (it == timeGroups.end()) {
					auto& group = timeGroups.emplace_back(TimeGroup{ target, control.columns, control.separation == "ExteriorWeather" });
					CheckResult(target->GetRawValue(group.initial.data(), 0, group.columns * 4));
					it = std::prev(timeGroups.end());
				}
				it->inputs[i] = control.variable;
			}
		}
	}

	void Stage::UpdateWeather(const Environment& a_env, bool a_interior) const
	{
		for (const auto& control : controls) {
			if (control.separation.empty())
				continue;
			const auto lookup = [&](unsigned index) -> const Vector& {
				const auto it = control.weather.find(index);
				return it == control.weather.end() ? control.base : it->second;
			};
			Vector result = control.base;
			if (!a_interior || control.separation != "ExteriorWeather") {
				const auto& current = lookup(a_env.groups[0]);
				const auto& previous = lookup(a_env.groups[1]);
				for (UINT i = 0; i < control.columns; ++i)
					result[i] = std::lerp(previous[i], current[i], a_env.weather[2]);
			}
			CheckResult(control.variable->SetRawValue(result.data(), 0, control.columns * 4));
		}
		for (const auto& group : timeGroups) {
			Vector result{};
			float total = 0;
			for (std::size_t i = 0; i < group.inputs.size(); ++i) {
				if (!group.inputs[i] || (a_interior && group.exterior))
					continue;
				const float weight = i < 4 ? a_env.time1[i] : i < 6  ? a_env.time2[i - 4] :
				                                          a_interior ? 1.0f :
				                                                       0.0f;
				if (weight <= 0)
					continue;
				Vector values{};
				CheckResult(group.inputs[i]->GetRawValue(values.data(), 0, group.columns * 4));
				for (UINT c = 0; c < group.columns; ++c)
					result[c] += values[c] * weight;
				total += weight;
			}
			for (UINT c = 0; c < group.columns; ++c)
				result[c] = total > 0 ? result[c] / total : group.initial[c];
			CheckResult(group.target->SetRawValue(result.data(), 0, group.columns * 4));
		}
	}

	bool Stage::Enabled(const Draw& a_draw) const
	{
		for (const auto& [name, inverted] : a_draw.bindings) {
			bool value{};
			const auto control = std::ranges::find(controls, name, &Control::key);
			auto* var = control == controls.end() ? effect->GetVariableByName(name.c_str()) : control->variable;
			if (var->IsValid() && SUCCEEDED(var->AsScalar()->GetBool(&value)) && value == inverted)
				return false;
		}
		return true;
	}

	void Stage::Resource(const char* a_name, View* a_view) const
	{
		auto* var = effect->GetVariableByName(a_name);
		if (var->IsValid())
			CheckResult(var->AsShaderResource()->SetResource(a_view));
	}

	void Stage::Set(const char* a_name, const Vector& a_value) const
	{
		auto* var = effect->GetVariableByName(a_name);
		if (!var->IsValid())
			return;
		D3DX11_EFFECT_TYPE_DESC desc{};
		CheckResult(var->GetType()->GetDesc(&desc));
		if (desc.Type == D3D_SVT_FLOAT && desc.Rows == 1 && !desc.Elements && desc.Columns <= 4)
			CheckResult(var->SetRawValue(a_value.data(), 0, desc.Columns * 4));
	}
}
