#include "Effect.h"
#include <REX/TScopeExit.h>
#include <charconv>
#include <cmath>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>

#include <DirectXTex.h>

#include "../ENBExtender.h"
#include "../IniSerialization.h"
#include "../Overlays/PresetOverlays.h"
#include "../PresetManager.h"
#include "../SettingManager.h"
#include "../TextureManager.h"
#include "SettingsPatches.h"
#include "ShaderPatches.h"

#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/SharedDataLayout.h"
#include "Utils/Bitmap.h"
#include "Utils/FileSystem.h"

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");

	// An FX pass can explicitly clear an unused stage on the fullscreen context.
	template <class T>
	bool ClearsStage(ID3DX11EffectPass* a_pass, auto a_describe, auto a_get)
	{
		D3DX11_PASS_SHADER_DESC desc{};
		winrt::com_ptr<T> shader;
		return SUCCEEDED((a_pass->*a_describe)(&desc)) && desc.pShaderVariable &&
		       SUCCEEDED((desc.pShaderVariable->*a_get)(desc.ShaderIndex, shader.put())) && !shader;
	}

	// Missing assignments inherit the previous pass. Explicit nulls clear the stage.
	const char* CheckPassOutput(ID3DX11EffectPass* a_pass, bool& a_inherits, bool& a_secondColor, D3DX11_STATE_BLOCK_MASK& mask)
	{
		if (!a_pass || !a_pass->IsValid() || FAILED(a_pass->ComputeStateBlockMask(&mask)))
			return "Cannot reflect the pass.";
		using Pass = ID3DX11EffectPass;
		using Shader = ID3DX11EffectShaderVariable;
		if ((mask.GS && !ClearsStage<ID3D11GeometryShader>(a_pass, &Pass::GetGeometryShaderDesc, &Shader::GetGeometryShader)) ||
			(mask.HS && !ClearsStage<ID3D11HullShader>(a_pass, &Pass::GetHullShaderDesc, &Shader::GetHullShader)) ||
			(mask.DS && !ClearsStage<ID3D11DomainShader>(a_pass, &Pass::GetDomainShaderDesc, &Shader::GetDomainShader)) ||
			(mask.CS && !ClearsStage<ID3D11ComputeShader>(a_pass, &Pass::GetComputeShaderDesc, &Shader::GetComputeShader)))
			return "Fullscreen passes support vertex and pixel shaders only.";
		if (mask.OMBlendState) {
			D3DX11_PASS_DESC desc{};
			if (FAILED(a_pass->GetDesc(&desc)) || !(desc.SampleMask & 1))
				return "The sample mask blocks the single-sample output.";
		}
		if (mask.VS) {
			D3DX11_PASS_SHADER_DESC vertex{};
			D3DX11_EFFECT_SHADER_DESC shader{};
			if (FAILED(a_pass->GetVertexShaderDesc(&vertex)) || !vertex.pShaderVariable || !vertex.pShaderVariable->IsValid() ||
				FAILED(vertex.pShaderVariable->GetShaderDesc(vertex.ShaderIndex, &shader)) || !shader.pBytecode)
				return "Missing vertex shader.";
		}
		a_inherits = !mask.VS || !mask.PS;
		if (!mask.PS)
			return nullptr;

		D3DX11_PASS_SHADER_DESC pixel{};
		D3DX11_EFFECT_SHADER_DESC shader{};
		if (FAILED(a_pass->GetPixelShaderDesc(&pixel)) || !pixel.pShaderVariable || !pixel.pShaderVariable->IsValid() ||
			FAILED(pixel.pShaderVariable->GetShaderDesc(pixel.ShaderIndex, &shader)) || !shader.pBytecode)
			return "Missing pixel shader.";

		bool writesColor = false;
		for (UINT index = 0; index < shader.NumOutputSignatureEntries; ++index) {
			D3D11_SIGNATURE_PARAMETER_DESC output{};
			if (FAILED(pixel.pShaderVariable->GetOutputSignatureElementDesc(pixel.ShaderIndex, index, &output)))
				return "Cannot reflect the pixel shader output.";
			if (output.SystemValueType != D3D_NAME_TARGET || !output.Mask)
				continue;
			if (output.SemanticIndex > 1)
				return "The pass requires another render target.";
			writesColor |= output.SemanticIndex == 0;
			a_secondColor |= output.SemanticIndex == 1;
		}
		return writesColor ? nullptr : "The pixel shader does not write SV_Target0.";
	}

	bool UsesSecondColor(const D3D11_RENDER_TARGET_BLEND_DESC& a_desc)
	{
		const auto second = [](D3D11_BLEND factor) {
			return factor == D3D11_BLEND_SRC1_COLOR || factor == D3D11_BLEND_INV_SRC1_COLOR ||
			       factor == D3D11_BLEND_SRC1_ALPHA || factor == D3D11_BLEND_INV_SRC1_ALPHA;
		};
		return a_desc.BlendEnable && (second(a_desc.SrcBlend) || second(a_desc.DestBlend) ||
										 second(a_desc.SrcBlendAlpha) || second(a_desc.DestBlendAlpha));
	}

	// A malformed selection keeps the shader default. Win32 profile reads
	// accept numeric prefixes, which can select a different technique.
	std::optional<int> ParseControlInteger(std::string a_value)
	{
		PresetIni::StripComment(a_value);
		const auto first = a_value.find_first_not_of(" \t\r\n");
		if (first == a_value.npos)
			return std::nullopt;
		auto* begin = a_value.data() + first;
		const auto* end = a_value.data() + a_value.find_last_not_of(" \t\r\n") + 1;
		if (*begin == '+') {
			++begin;
			if (begin == end || *begin < '0' || *begin > '9')
				return std::nullopt;
		}
		int value{};
		const auto [ptr, ec] = std::from_chars(begin, end, value);
		if (ec == std::errc{} && ptr == end)
			return value;
		return std::nullopt;
	}

	// FO4: the bytecode of identical preprocessed source is kept for the session, at most 32 entries
	// and 16 MiB of source plus bytecode, so reloading a preset does not recompile it; the effect object is still created anew.
	struct EffectCache
	{
		struct Entry
		{
			std::string source;
			winrt::com_ptr<ID3DBlob> code;

			std::size_t Size() const { return source.size() + code->GetBufferSize(); }
		};

		winrt::com_ptr<ID3DBlob> Find(const std::string& a_source)
		{
			std::scoped_lock lock(mutex);
			const auto entry = std::find_if(entries.begin(), entries.end(), [&](const Entry& a_entry) { return a_entry.source == a_source; });
			if (entry == entries.end())
				return nullptr;
			entries.splice(entries.begin(), entries, entry);
			return entry->code;
		}

		void Store(const std::string& a_source, const winrt::com_ptr<ID3DBlob>& a_code)
		{
			constexpr std::size_t budget = 16 * 1024 * 1024;
			const auto size = a_source.size() + a_code->GetBufferSize();
			std::scoped_lock lock(mutex);
			if (size > budget || std::any_of(entries.begin(), entries.end(), [&](const Entry& a_entry) { return a_entry.source == a_source; }))
				return;
			while (!entries.empty() && (used + size > budget || entries.size() >= 32)) {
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
	EffectCache effectCache;

	bool Ident(char c)
	{
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
	}

	std::size_t FadeComparison(std::string_view source, std::size_t start)
	{
		constexpr auto space = " \t\r\n";
		auto pos = start;
		for (std::string_view token : { "Params01", "[", "5", "]", "." }) {
			pos = source.find_first_not_of(space, pos);
			if (pos == source.npos || !source.substr(pos).starts_with(token))
				return 0;
			pos += token.size();
		}
		pos = source.find_first_not_of(space, pos);
		if (pos == source.npos || (source[pos] != 'w' && source[pos] != 'a'))
			return 0;
		++pos;
		if (pos < source.size() && Ident(source[pos]))
			return 0;
		const auto left = start ? source.find_last_not_of(space, start - 1) : source.npos;
		if (left != source.npos && (source[left] == '.' || (left + 1 == start && Ident(source[left]))))
			return 0;
		const auto right = source.find_first_not_of(space, pos);
		const auto comparison = [](std::string_view op) {
			return op == "<" || op == ">" || op == "==" || op == "!=" || op == "<=" || op == ">=";
		};
		if (left != source.npos && (comparison(source.substr(left, 1)) || (left && comparison(source.substr(left - 1, 2)))))
			return pos;
		if (right != source.npos && (comparison(source.substr(right, 1)) || comparison(source.substr(right, 2))))
			return pos;
		return 0;
	}

	// FO4: Fallout 4's enbeffect.fx reads enbpalette.bmp through TexturePalette when [COLORCORRECTION] UsePaletteTexture is on and the
	// file exists, as ENB arranges it.
	bool UsesPalette(const Effect& effect)
	{
		return effect.GetName() == "enbeffect.fx" && SettingManager::GetSingleton().GetValue<bool>("UsePaletteTexture", "COLORCORRECTION") &&
		       std::filesystem::is_regular_file(PresetManager::ResolveAssetPath(effect.GetFilePath().parent_path(), "enbpalette.bmp"));
	}

	// FO4: some Fallout 4 presets detect Night Eye by comparing the image-space fade amount in Params01[5].w. The game's ISHDR owns the
	// actual fade, so that row stays neutral for ordinary lerps and only the comparisons read the amount, from FO4FadeAmount.
	void ExposeFadeAmount(std::string& source)
	{
		if (source.contains("FO4FadeAmount"))
			return;
		std::string result;
		result.reserve(source.size());
		bool quoted = false;
		bool fade = false;
		for (std::size_t i = 0; i < source.size();) {
			const char c = source[i];
			if (c == '"' && (i == 0 || source[i - 1] != '\\'))
				quoted = !quoted;
			if (!quoted && c == 'P' && std::string_view(source).substr(i).starts_with("Params01")) {
				if (const auto end = FadeComparison(source, i)) {
					result += "FO4FadeAmount";
					fade = true;
					i = end;
					continue;
				}
			}
			result += source[i++];
		}
		if (fade)
			source = "float FO4FadeAmount;\n" + result;
	}
}

std::filesystem::path Effect::GetFilePath() const
{
	return PresetManager::GetSingleton().GetEffectDirectory() / GetName();
}

bool Effect::Load()
{
	const auto iniPath = PresetManager::GetSingleton().GetSeriesFile(GetName() + ".ini");
	// FO4: the user's overrides are read over the author's ini, and count when the author shipped none.
	const auto& overrides = PresetManager::GetSingleton().GetOverrides();

	if (!std::filesystem::exists(iniPath) && !overrides.Has(iniPath, GetName())) {
		L->info("[EFFECTS11] Could not find ini file '{}' for effect '{}', using defaults", Util::PathHelpers::ToUtf8(iniPath), GetName());
		// Patches force off preset effects that clash with Community Shaders, so they apply without an ini too
		Util::SettingsPatches::Apply(*this);
		CaptureBaseValues();
		CaptureSavedValues();
		return true;
	}

	std::string section = GetName();
	std::transform(section.begin(), section.end(), section.begin(), ::toupper);

	// Build a normalized lookup from INI keys to handle whitespace differences
	// around dots (D3DPreprocess vs ENB's #x produce different spacing).
	std::unordered_multimap<std::string, std::string> normalizedIniKeys;
	const PresetIni ini(iniPath);
	for (const auto& [iniKey, value] : ini.GetEntries(section))
		normalizedIniKeys.emplace(NormalizeIniKey(iniKey), iniKey);
	const bool keyListComplete = !normalizedIniKeys.empty();

	// FO4: a key the user's overrides hold is present too.
	std::unordered_set<std::string> overrideKeys;
	overrides.CollectKeys(iniPath, section, overrideKeys);

	auto findIniKey = [&](const std::string& key) -> const std::string& {
		// Save writes the literal key. Only fall back to a different dot spacing when that key is absent.
		auto [first, last] = normalizedIniKeys.equal_range(NormalizeIniKey(key));
		for (auto it = first; it != last; ++it)
			if (_stricmp(it->second.c_str(), key.c_str()) == 0)
				return key;
		return first != last ? first->second : key;
	};

	for (auto& uiVar : uiVariables) {
		if (uiVar.isLabel)
			continue;
		if (!uiVar.effectVariable && !uiVar.isDefine)
			continue;
		std::string iniKey = GetVariableIniKey(uiVar);
		if (iniKey.empty())
			continue;

		bool isPerComponent = IsPerComponentVector(uiVar);
		if (isPerComponent) {
			int numComponents = (uiVar.type == UIVariableType::Float2) ? 2 : (uiVar.type == UIVariableType::Float3) ? 3 :
			                                                                                                          4;
			const auto& alias = uiVar.hasRootAlias ? uiVar.displayName : uiVar.componentAlias;
			for (int i = 0; i < numComponents; ++i) {
				std::string compKey = (uiVar.useLegacyKey[i] ? uiVar.legacyKey : iniKey) + kComponentSuffixes[i];
				// Older saves can leave one component at the root. An empty grouped key still takes precedence.
				if (const auto normalizedKey = NormalizeIniKey(compKey); !alias.empty() && keyListComplete && !normalizedIniKeys.contains(normalizedKey) && !overrideKeys.contains(normalizedKey))
					compKey = alias + kComponentSuffixes[i];
				const auto& realKey = findIniKey(compKey);
				std::vector<char> valueBuffer(1024);
				DWORD result = overrides.ReadString(section.c_str(), realKey.c_str(), "", valueBuffer.data(), 1024, ini);
				if (result > 0) {
					try {
						const float component = std::stof(valueBuffer.data());
						if (std::isfinite(component))
							uiVar.vectorValue[i] = component;
					} catch (...) {}
				}
			}
			if (uiVar.effectVariable)
				uiVar.effectVariable->AsVector()->SetFloatVector(uiVar.vectorValue);
		} else {
			const auto& realKey = findIniKey(uiVar.useLegacyKey[0] ? uiVar.legacyKey : iniKey);
			std::vector<char> valueBuffer(1024);
			DWORD result = overrides.ReadString(section.c_str(), realKey.c_str(), "", valueBuffer.data(), 1024, ini);
			if (result > 0) {
				std::string value(valueBuffer.data());
				if (uiVar.isDefine)
					PresetIni::StripComment(value);
				LoadVariableFromString(uiVar, value);
			}
		}
	}

	if (!uiTechniques.empty()) {
		char choice[1024];
		const auto length = overrides.ReadString(section.c_str(), "TECHNIQUE", "", choice, sizeof(choice), ini);
		if (length && length < sizeof(choice) - 1) {
			if (auto index = ParseControlInteger(choice)) {
				const int number = *index < 0 ? 1 : *index;
				const int offset = SupportsNoTechnique() ? 0 : 1;
				selectedTechniqueIndex = static_cast<uint32_t>(std::clamp(number - offset, 0, static_cast<int>(uiTechniques.size()) - 1));
			}
		}
	}

	Util::SettingsPatches::Apply(*this);
	CaptureBaseValues();
	CaptureSavedValues();

	L->debug("[EFFECTS11] Loaded settings from '{}' for effect '{}'", Util::PathHelpers::ToUtf8(iniPath), GetName());
	return true;
}

void Effect::CaptureBaseValue(UIVariable& uiVar)
{
	if (uiVar.type == UIVariableType::Float)
		uiVar.baseFloatValue = uiVar.floatValue;
	std::copy(std::begin(uiVar.vectorValue), std::end(uiVar.vectorValue), std::begin(uiVar.baseVectorValue));
}

void Effect::CaptureDefaultValue(UIVariable& uiVar)
{
	// #define-backed values are read from the preset ini while preprocessing; InsertUIDefines records their default
	if (uiVar.isLabel || uiVar.isDefine || !uiVar.effectVariable)
		return;
	switch (uiVar.type) {
	case UIVariableType::Float:
		uiVar.defaultFloatValue = uiVar.floatValue;
		break;
	case UIVariableType::Int:
		uiVar.defaultIntValue = uiVar.intValue;
		break;
	case UIVariableType::Bool:
		uiVar.defaultBoolValue = uiVar.boolValue;
		break;
	default:
		std::copy(std::begin(uiVar.vectorValue), std::end(uiVar.vectorValue), std::begin(uiVar.defaultVectorValue));
		break;
	}
	uiVar.hasDefaultValue = true;
}

bool Effect::RestoreDefaultValue(UIVariable& uiVar)
{
	if (!uiVar.hasDefaultValue)
		return false;
	switch (uiVar.type) {
	case UIVariableType::Float:
		uiVar.floatValue = uiVar.defaultFloatValue;
		break;
	case UIVariableType::Int:
		uiVar.intValue = uiVar.defaultIntValue;
		break;
	case UIVariableType::Bool:
		uiVar.boolValue = uiVar.defaultBoolValue;
		break;
	default:
		std::copy(std::begin(uiVar.defaultVectorValue), std::end(uiVar.defaultVectorValue), std::begin(uiVar.vectorValue));
		break;
	}
	return true;
}

void Effect::RestoreDefaultValues()
{
	for (auto& uiVar : uiVariables)
		RestoreDefaultValue(uiVar);
	selectedTechniqueIndex = defaultTechniqueIndex;
}

void Effect::CaptureBaseValues()
{
	for (auto& uiVar : uiVariables)
		CaptureBaseValue(uiVar);
}

std::vector<std::pair<std::string, std::string>> Effect::SerializeValues() const
{
	std::vector<std::pair<std::string, std::string>> values;
	std::unordered_map<std::string, size_t> indexByKey;
	// Variables can share an ini key; the last one written wins, as it did on disk
	const auto add = [&](std::string key, std::string value) {
		if (const auto [existing, inserted] = indexByKey.try_emplace(key, values.size()); !inserted)
			values[existing->second].second = std::move(value);
		else
			values.emplace_back(std::move(key), std::move(value));
	};
	for (const auto& uiVar : uiVariables) {
		if (uiVar.isLabel || uiVar.isPatched)
			continue;
		if (!uiVar.effectVariable && !uiVar.isDefine)
			continue;
		std::string iniKey = GetVariableIniKey(uiVar);
		if (iniKey.empty())
			continue;

		if (!IsPerComponentVector(uiVar) && uiVar.useLegacyKey[0])
			iniKey = uiVar.legacyKey;
		const bool useBase = IsWeatherSeparated(uiVar);
		const float* vectorValue = useBase ? uiVar.baseVectorValue : uiVar.vectorValue;

		switch (uiVar.type) {
		case UIVariableType::Float:
			add(std::move(iniKey), Effects11Util::Ini::FormatFloat(useBase ? uiVar.baseFloatValue : uiVar.floatValue));
			break;
		case UIVariableType::Int:
			add(std::move(iniKey), std::to_string(uiVar.intValue));
			break;
		case UIVariableType::Bool:
			add(std::move(iniKey), uiVar.boolValue ? "true" : "false");
			break;
		case UIVariableType::Float2:
		case UIVariableType::Float3:
		case UIVariableType::Float4:
			{
				const int numComponents = GetComponentCount(uiVar.type);
				if (IsPerComponentVector(uiVar)) {
					for (int i = 0; i < numComponents; ++i)
						add((uiVar.useLegacyKey[i] ? uiVar.legacyKey : iniKey) + kComponentSuffixes[i], Effects11Util::Ini::FormatFloat(vectorValue[i]));
				} else {
					add(std::move(iniKey), Effects11Util::Ini::FormatFloatList({ vectorValue, static_cast<size_t>(numComponents) }));
				}
				break;
			}
		}
	}
	add("TECHNIQUE", std::to_string(selectedTechniqueIndex + (SupportsNoTechnique() ? 0u : 1u)));
	return values;
}

void Effect::CaptureSavedValues()
{
	savedValues.clear();
	for (auto& [key, value] : SerializeValues())
		savedValues.insert_or_assign(std::move(key), std::move(value));
}

bool Effect::IsFinite(const UIVariable& value)
{
	const bool separated = IsWeatherSeparated(value);
	switch (value.type) {
	case UIVariableType::Float:
		return std::isfinite(value.floatValue) && (!separated || std::isfinite(value.baseFloatValue));
	case UIVariableType::Float2:
	case UIVariableType::Float3:
	case UIVariableType::Float4:
		for (int c = 0; c < GetComponentCount(value.type); ++c)
			if (!std::isfinite(value.vectorValue[c]) || (separated && !std::isfinite(value.baseVectorValue[c])))
				return false;
		break;
	default:
		break;
	}
	return true;
}

bool Effect::HasFiniteValues() const
{
	return std::ranges::all_of(uiVariables, IsFinite);
}

std::unordered_map<std::string, std::string> Effect::ChangedDefines() const
{
	std::unordered_map<std::string, std::string> changes;
	if (uiDefines.empty())
		return changes;
	for (const auto& variable : uiVariables) {
		if (!variable.isDefine || variable.isPatched || variable.isLabel)
			continue;
		const auto key = variable.useLegacyKey[0] ? variable.legacyKey : GetVariableIniKey(variable);
		changes.try_emplace(key);
	}
	for (auto& [key, value] : SerializeValues()) {
		const auto it = changes.find(key);
		if (it == changes.end())
			continue;
		if (const auto saved = savedValues.find(key); saved != savedValues.end() && saved->second == value)
			changes.erase(it);
		else
			it->second = value == "true" ? "1" : value == "false" ? "0" :
			                                                        std::move(value);
	}
	return changes;
}

bool Effect::Save()
{
	// Nothing loaded means nothing to persist; writing would leave stub ini files in the preset
	if (!IsCompiled())
		return true;
	if (!HasFiniteValues())
		return false;
	assert(!Overlays::Manager::GetSingleton().IsApplied() && "save inside Overlays::Manager::RemovedScope");

	const std::filesystem::path iniPath = PresetManager::GetSingleton().GetENBSeriesPath() / (GetName() + ".ini");

	std::string section = GetName();
	std::transform(section.begin(), section.end(), section.begin(), ::toupper);

	std::vector<PresetEdit> edits;
	for (auto& [key, value] : SerializeValues()) {
		if (const auto saved = savedValues.find(key); saved != savedValues.end() && saved->second == value)
			continue;
		edits.emplace_back(section, std::move(key), std::move(value));
	}
	if (!PresetManager::GetSingleton().GetOverrides().Save(iniPath, edits))
		return false;
	for (auto& edit : edits)
		savedValues.insert_or_assign(std::move(edit.key), std::move(edit.value));
	if (!edits.empty())
		L->info("[EFFECTS11] Saved {} setting(s) to '{}' for effect '{}'", edits.size(), Util::PathHelpers::ToUtf8(iniPath), GetName());

	return SaveWeatherOverrides();
}

bool Effect::Apply()
{
	L->info("[EFFECTS11] Applying effect '{}'", GetName());

	Unload();

	// FO4: a texture that exists but cannot be read fails the load.
	if (!LoadFXFile() || !errors.empty()) {
		if (!filePresent) {
			// A missing optional effect is normal, a missing required one means there is no preset
			if (IsRequired()) {
				L->error("[EFFECTS11] Required effect file not found: '{}'", Util::PathHelpers::ToUtf8(GetFilePath()));
				return false;
			}
			L->info("[EFFECTS11] Effect file not found, skipping: '{}'", Util::PathHelpers::ToUtf8(GetFilePath()));
			return true;
		}
		// The file exists but could not be read or compiled; errors holds the specific reason
		L->error("[EFFECTS11] Failed to load '{}': {}", Util::PathHelpers::ToUtf8(GetFilePath()), errors.empty() ? "unknown error" : errors.back());
		return false;
	}

	if (!Load()) {
		errors.push_back("Failed to load settings");
		L->error("[EFFECTS11] Failed to load settings for effect '{}'", GetName());
		return false;
	}

	CreateEffectTextures();

	for (const auto& entry : techniques)
		for (const auto& info : entry.second)
			if (!info.renderTargetName.empty() && !effectTextureCache.contains(info.renderTargetName))
				GetCachedCommonTexture(info.renderTargetName);

	L->info("[EFFECTS11] Successfully applied effect '{}'", GetName());
	return true;
}

void Effect::Unload()
{
	techniques.clear();
	variables.clear();
	customTextureCache.clear();
	customTextureVariables.clear();
	uiVariables.clear();
	separators.clear();
	externBindings.clear();
	effectTextureCache.clear();
	passInputCopy = {};
	uiTechniques.clear();
	selectedTechniqueIndex = defaultTechniqueIndex = 0;
	groupMeta.clear();
	techniqueDropdown = {};
	sourceGroupMap.clear();
	sourceOrderMap.clear();

	ClearVariableCache();

	effect = nullptr;

	filePresent = false;
	errors.clear();
	warnings.clear();

	L->info("[EFFECTS11] Unloaded effect '{}'", GetName());
}

bool Effect::LoadFXFile()
{
	const auto filePath = PresetManager::GetSingleton().ResolvePresetFile(GetFilePath());

	if (!std::filesystem::exists(filePath)) {
		filePresent = false;
		return false;
	}
	filePresent = true;

	std::ifstream mainFile(filePath, std::ios::binary | std::ios::ate);
	if (!mainFile.is_open()) {
		errors.push_back("Failed to open effect file: " + Util::PathHelpers::ToUtf8(filePath));
		return false;
	}

	std::streamsize size = mainFile.tellg();
	if (size < 0) {
		errors.push_back("Failed to determine size of effect file: " + Util::PathHelpers::ToUtf8(filePath));
		return false;
	}
	mainFile.seekg(0, std::ios::beg);
	std::string sourceCode(size, '\0');
	if (!mainFile.read(sourceCode.data(), size)) {
		errors.push_back("Failed to read effect file: " + Util::PathHelpers::ToUtf8(filePath));
		return false;
	}
	mainFile.close();

	// FO4: the per-stage settings stay in enbseries even for FX at the preset root.
	const auto iniFilePath = PresetManager::GetSingleton().GetSeriesFile(GetName() + ".ini");
	if (ENBExtender::IsEncryptedSource(sourceCode)) {
		uiDefines.clear();
		std::string error;
		if (!ENBExtender::CreateEncryptedEffect(filePath, effect, error)) {
			errors.push_back(error);
			return false;
		}
		ReflectCompiledEffect();
		ENBExtender::ResolveCompiledGroups(*this, iniFilePath);
		L->info("[EFFECTS11] Loaded encrypted FX file through ENB Extender: {}", Util::PathHelpers::ToUtf8(filePath));
		return true;
	}

	const auto effectDirectory = filePath.parent_path();
	std::string iniSection = GetName();
	std::transform(iniSection.begin(), iniSection.end(), iniSection.begin(), ::toupper);

	uiDefines.clear();
	Util::ShaderPatches::Apply(GetName().c_str(), sourceCode);
	// FO4: Fallout 4's enbeffect.fx is compiled with these two macros according to [COLORCORRECTION], as ENB defines them.
	if (UsesPalette(*this))
		sourceCode.insert(0, "#define E_CC_PALETTE 1\n");
	if (GetName() == "enbeffect.fx" && SettingManager::GetSingleton().GetValue<bool>("UseProceduralCorrection", "COLORCORRECTION"))
		sourceCode.insert(0, "#define E_CC_PROCEDURAL 1\n");
	ENBExtender::ConvertExtenderSyntax(sourceCode, effectDirectory, uiDefines, iniFilePath, iniSection);

	std::vector<std::string> stringifyMacros;
	ENBExtender::StripStringifyDefines(sourceCode, stringifyMacros);

	auto filePathStr = Util::PathHelpers::ToUtf8(filePath);

	auto compile = [&](const std::string& source, ID3DInclude* include) -> bool {
		winrt::com_ptr<ID3DBlob> compiled = include ? nullptr : effectCache.Find(source), err;
		const bool cached = compiled != nullptr;
		// FO4: optimisation level 3, where Skyrim takes the default.
		HRESULT hr = cached ? S_OK : D3DCompile(source.c_str(), source.size(), filePathStr.c_str(), nullptr, include, nullptr, "fx_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, compiled.put(), err.put());
		if (FAILED(hr)) {
			if (err) {
				std::string raw(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize());
				std::string filtered;
				std::istringstream stream(raw);
				std::string line;
				while (std::getline(stream, line))
					if (!line.empty() && line.find("warning X4717") == std::string::npos)
						filtered += line + "\n";
				if (!filtered.empty())
					L->warn("[EFFECTS11] D3DCompile failed for '{}': {}", filePathStr, filtered);
			}
			return false;
		}
		if (FAILED(D3DX11CreateEffectFromMemory(compiled->GetBufferPointer(),
				compiled->GetBufferSize(), 0, cs::engine::GetDevice(), effect.put())))
			return false;
		if (!include && !cached)
			effectCache.Store(source, compiled);
		return true;
	};

	auto preprocess = [&](const std::string& source, ID3DInclude* include) -> std::string {
		winrt::com_ptr<ID3DBlob> blob, err;
		if (FAILED(D3DPreprocess(source.c_str(), source.size(), filePathStr.c_str(),
				nullptr, include, blob.put(), err.put())) ||
			!blob)
			return {};
		return { static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize() };
	};

	auto tryPreprocessAndCompile = [&](const std::string& source, ID3DInclude* include,
									   const std::vector<std::string>& extraStringifyMacros = {}) -> bool {
		auto pp = preprocess(source, include);
		if (pp.empty())
			return false;
		if (!extraStringifyMacros.empty())
			ENBExtender::ExpandStringifyMacros(pp, extraStringifyMacros);
		ENBExtender::ParseSourceGroupScopes(pp, *this);
		ENBExtender::StripLineDirectives(pp);
		if (GetName() == "enbeffect.fx")
			ExposeFadeAmount(pp);
		return compile(pp, nullptr);
	};

	bool compiled = false;

	{
		ENBExtender::PresetInclude ppInclude(effectDirectory, uiDefines, iniFilePath, iniSection);
		auto pp = preprocess(sourceCode, &ppInclude);
		if (!pp.empty()) {
			auto allMacros = stringifyMacros;
			auto& inclMacros = ppInclude.GetStringifyMacros();
			allMacros.insert(allMacros.end(), inclMacros.begin(), inclMacros.end());
			if (!allMacros.empty())
				ENBExtender::ExpandStringifyMacros(pp, allMacros);
			ENBExtender::ParseSourceGroupScopes(pp, *this);
			ENBExtender::StripLineDirectives(pp);
			if (GetName() == "enbeffect.fx")
				ExposeFadeAmount(pp);
			compiled = compile(pp, nullptr);
		}
	}

	if (!compiled) {
		std::vector<std::filesystem::path> dirs = { effectDirectory };
		std::unordered_set<std::string> visited;
		auto inlined = ENBExtender::InlineIncludes(sourceCode, effectDirectory, iniFilePath, iniSection, dirs, visited, uiDefines);
		ENBExtender::ExpandStringificationMacros(inlined);
		compiled = tryPreprocessAndCompile(inlined, nullptr);
	}

	if (!compiled) {
		ENBExtender::PresetInclude includeHandler(effectDirectory, uiDefines, iniFilePath, iniSection);
		winrt::com_ptr<ID3DBlob> compiledShader, errorBlob;
		// FO4: the same optimisation level as the first attempt.
		HRESULT hr = D3DCompile(sourceCode.c_str(), sourceCode.size(), filePathStr.c_str(),
			nullptr, &includeHandler, nullptr, "fx_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, compiledShader.put(), errorBlob.put());
		if (FAILED(hr)) {
			std::string errorMsg = "Compilation failed";
			if (errorBlob) {
				std::string raw(static_cast<const char*>(errorBlob->GetBufferPointer()), errorBlob->GetBufferSize());
				errorMsg.clear();
				L->error("[EFFECTS11] Effect compilation failed for '{}'", filePathStr);
				std::istringstream errorStream(raw);
				std::string errorLine;
				while (std::getline(errorStream, errorLine))
					if (!errorLine.empty() && errorLine.find("warning X4717") == std::string::npos) {
						L->error("[EFFECTS11]   {}", errorLine);
						errorMsg += errorLine + "\n";
					}
				if (errorMsg.empty())
					errorMsg = "Compilation failed";
			}
			errors.push_back(errorMsg);
			return false;
		}
		if (FAILED(D3DX11CreateEffectFromMemory(compiledShader->GetBufferPointer(),
				compiledShader->GetBufferSize(), 0, cs::engine::GetDevice(), effect.put()))) {
			errors.push_back("Failed to create effect from compiled shader");
			return false;
		}
	}

	ReflectCompiledEffect();

	L->info("[EFFECTS11] Successfully loaded FX file: {}", filePathStr);
	return true;
}

void Effect::ReflectCompiledEffect()
{
	EnumerateAllVariables();
	SetupCustomTextures();
	LoadTechniques();
	LoadUITechniques();

	LoadUIVariables();
}

bool Effect::ExecuteChecked()
{
	passFailed = false;
	Execute();
	return !passFailed;
}

// FX11 updates resources and constants only for stages assigned by Apply.
// When a pass inherits a shader, refresh its bindings with the new inputs.
// Keep the last writer of each state in draw order so an older blend or
// rasterizer setting cannot overwrite a newer one. No draws are repeated.
struct Effect::PassSequence
{
	struct Assignment
	{
		ID3DX11EffectPass* pass;
		unsigned states;
	};
	Assignment active[5]{};
	size_t count = 0;
	ID3D11InputLayout* layout = nullptr;
	ID3DX11EffectPass* pixel = nullptr;

	bool Apply(ID3D11DeviceContext* a_context, ID3DX11EffectPass* a_pass, ID3D11InputLayout* a_layout, bool a_track)
	{
		if (a_track) {
			D3DX11_STATE_BLOCK_MASK mask{};
			if (FAILED(a_pass->ComputeStateBlockMask(&mask)))
				return false;
			const unsigned writes = (mask.VS ? 1u : 0u) | (mask.PS ? 2u : 0u) | (mask.OMBlendState ? 4u : 0u) |
			                        (mask.OMDepthStencilState ? 8u : 0u) | (mask.RSRasterizerState ? 16u : 0u);
			size_t kept = 0;
			for (size_t i = 0; i < count; ++i) {
				const auto states = active[i].states & ~writes;
				if (!states)
					continue;
				auto* previous = active[i].pass;
				if ((!mask.VS || !mask.PS) && FAILED(previous->Apply(0, a_context)))
					return false;
				active[kept++] = { previous, states };
			}
			if (writes)
				active[kept++] = { a_pass, writes };
			count = kept;
			if (mask.VS)
				layout = a_layout;
			if (mask.PS)
				pixel = a_pass;
		} else {
			layout = a_layout;
			pixel = a_pass;
		}
		return SUCCEEDED(a_pass->Apply(0, a_context));
	}
};

Effect::TechniqueSequenceResult Effect::ExecuteTechniqueSequence(const std::string& a_baseTechniqueName, ID3D11ShaderResourceView* a_input, TextureManager::Texture& a_output, TextureManager::Texture& a_temp)
{
	if (!IsCompiled() || !effect)
		return {};

	if (a_baseTechniqueName.empty())
		return {};

	auto sequenceIt = techniques.find(a_baseTechniqueName);
	if (sequenceIt == techniques.end())
		return {};

	auto& sequence = sequenceIt->second;
	if (sequence.empty())
		return {};

	auto* cachedVar = HasCustomTexture("TextureColor") ? nullptr : GetCachedVariable("TextureColor");
	auto sourceTexture = cachedVar ? cachedVar->AsShaderResource() : nullptr;

	PassSequence bindings;
	uint32_t passOffset = 0;
	bool wroteChain = false;
	bool targetInOutput = false;
	bool targetInTemp = false;

	auto* inputSRV = a_input;

	for (size_t i = 0; i < sequence.size(); ++i) {
		auto& techniqueInfo = sequence[i];

		if (!techniqueInfo.technique)
			continue;

		if (!IsTechniqueEnabled(techniqueInfo))
			continue;

		auto* target = targetInOutput ? &a_temp : &a_output;
		if (!techniqueInfo.renderTargetName.empty())
			target = GetRenderTarget(techniqueInfo.renderTargetName, target);

		if (sourceTexture && sourceTexture->IsValid()) {
			// Keep the chain input intact when the current pass uses a private copy.
			auto* source = inputSRV && inputSRV == target->srv.get() ? CopyPassInput(*target) : inputSRV;
			sourceTexture->SetResource(source);
		}

		const bool rendered = RenderPasses(bindings, techniqueInfo.technique.get(), *target, passOffset, &techniqueInfo);
		passOffset += techniqueInfo.passCount;
		if (!rendered) {
			passFailed = true;
			return {};
		}

		// An unresolved RenderTarget falls back to the regular output.
		if (target == &a_output || target == &a_temp) {
			wroteChain = true;
			targetInOutput = (target == &a_output);
			targetInTemp = !targetInOutput;
			inputSRV = target->srv.get();
		}
	}

	return { wroteChain, targetInOutput, targetInTemp };
}

ID3DX11EffectTechnique* Effect::GetEnabledHelper(const std::string& techniqueName)
{
	if (!IsCompiled() || !effect)
		return nullptr;

	auto* technique = effect->GetTechniqueByName(techniqueName.c_str());
	if (!technique || !technique->IsValid())
		return nullptr;

	// A preset can hold its meter by switching off the helper through its UIBinding.
	if (const auto sequence = techniques.find(techniqueName); sequence != techniques.end() && !sequence->second.empty() && !IsTechniqueEnabled(sequence->second.front()))
		return nullptr;
	return technique;
}

bool Effect::ExecuteTechnique(const std::string& techniqueName, TextureManager::Texture& output)
{
	auto* technique = GetEnabledHelper(techniqueName);
	if (!technique)
		return false;
	PassSequence bindings;
	if (RenderPasses(bindings, technique, output))
		return true;
	passFailed = true;
	return false;
}

// Reflect live bindings, since many presets declare all targets in a common include.
// If reflection fails, keep the input available.
bool Effect::PassReadsResource(ID3DX11EffectPass* pass, const char* name)
{
	if (!pass || !pass->IsValid())
		return false;
	D3DX11_PASS_SHADER_DESC shaders[2]{};
	if (FAILED(pass->GetVertexShaderDesc(&shaders[0])) || FAILED(pass->GetPixelShaderDesc(&shaders[1])))
		return true;
	for (const auto& shader : shaders) {
		if (!shader.pShaderVariable || !shader.pShaderVariable->IsValid())
			continue;
		D3DX11_EFFECT_SHADER_DESC shaderDesc{};
		if (FAILED(shader.pShaderVariable->GetShaderDesc(shader.ShaderIndex, &shaderDesc)))
			return true;
		if (!shaderDesc.pBytecode)
			continue;
		winrt::com_ptr<ID3D11ShaderReflection> reflection;
		if (FAILED(D3DReflect(shaderDesc.pBytecode, shaderDesc.BytecodeLength, IID_PPV_ARGS(reflection.put()))))
			return true;
		D3D11_SHADER_INPUT_BIND_DESC input{};
		if (SUCCEEDED(reflection->GetResourceBindingDescByName(name, &input)))
			return true;
	}
	return false;
}

void Effect::SetupCustomTextures()
{
	for (auto& [varName, effectVar] : variables) {
		std::string resourceName = GetUIAnnotation(effectVar.get(), "ResourceName");
		if (resourceName.empty() && varName == "TexturePalette" && UsesPalette(*this))
			resourceName = "enbpalette.bmp";
		if (resourceName.empty())
			continue;

		auto* shaderResourceVar = effectVar->AsShaderResource();
		if (!shaderResourceVar || !shaderResourceVar->IsValid())
			continue;
		// Reserve the name even on a missing file. Another preset may have used it as a side target.
		customTextureVariables.insert(varName);
		shaderResourceVar->SetResource(LoadTextureFromFile(resourceName));
	}
}

ID3D11ShaderResourceView* Effect::LoadTextureFromFile(const std::string& filename)
{
	auto device = cs::engine::GetDevice();

	auto cacheIt = customTextureCache.find(filename);
	if (cacheIt != customTextureCache.end())
		return cacheIt->second.get();

	// FO4: a texture is read only from inside the preset, a missing one leaves its input unbound and is
	// reported by path, and one that exists but cannot be read fails the load.
	const auto relative = std::filesystem::path(filename).lexically_normal();
	const auto filepath = PresetManager::ResolveAssetPath(GetFilePath().parent_path(), relative);
	if (filepath.empty()) {
		errors.push_back("ResourceName must be relative to the preset.");
		return nullptr;
	}
	std::error_code ec;
	if (!std::filesystem::exists(filepath, ec)) {
		auto warning = std::format("Missing texture {}. Its shader input is unbound.", Util::PathHelpers::ToUtf8(relative.generic_u8string()));
		if (std::find(warnings.begin(), warnings.end(), warning) == warnings.end()) {
			L->warn("[EFFECTS11] {}: {}", GetName(), warning);
			warnings.push_back(std::move(warning));
		}
		return nullptr;
	}

	winrt::com_ptr<ID3D11ShaderResourceView> srv;

	DirectX::ScratchImage image;
	HRESULT hr = DirectX::LoadFromDDSFile(filepath.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image);
	// FO4: the thread that loads effects can be outside a COM apartment in Fallout 4, where DirectXTex's WIC reader fails.
	// DecodeBitmap enters one itself and returns the stored numbers as UNORM, with no colour transform and no sRGB format.
	std::string decodeError;
	if (FAILED(hr)) {
		try {
			image = cs::util::DecodeBitmap(filepath);
			hr = S_OK;
		} catch (const std::exception& e) {
			decodeError = e.what();
		}
	}
	if (SUCCEEDED(hr))
		hr = DirectX::CreateShaderResourceView(device, image.GetImages(), image.GetImageCount(), image.GetMetadata(), srv.put());

	if (FAILED(hr)) {
		L->error("[EFFECTS11] Failed to load texture file: {} (HRESULT: 0x{:08X})", Util::PathHelpers::ToUtf8(filepath), static_cast<uint32_t>(hr));
		errors.push_back(decodeError.empty() ? std::format("Could not read {} ({:#x})", Util::PathHelpers::ToUtf8(filepath), static_cast<uint32_t>(hr)) : decodeError);
		return nullptr;
	}

	winrt::com_ptr<ID3D11Resource> textureResource;
	srv->GetResource(textureResource.put());
	// FO4: the annotation helper takes a finished name, not a printf format.
	cs::render::annotation::SetName(textureResource.get(), std::format("Effects11::{}", filename));
	cs::render::annotation::SetName(srv.get(), std::format("Effects11::{} SRV", filename));

	customTextureCache[filename] = srv;
	return srv.get();
}

void Effect::LoadTechniques()
{
	D3DX11_EFFECT_DESC effectDesc;
	if (FAILED(effect->GetDesc(&effectDesc)))
		return;

	for (UINT g = 0; g < effectDesc.Groups; ++g) {
		auto group = effect->GetGroupByIndex(g);
		if (!group || !group->IsValid())
			continue;

		D3DX11_GROUP_DESC groupDesc;
		if (FAILED(group->GetDesc(&groupDesc)))
			continue;

		bool isNamedGroup = groupDesc.Name && groupDesc.Name[0];

		for (UINT t = 0; t < groupDesc.Techniques; ++t) {
			auto technique = group->GetTechniqueByIndex(t);
			if (!technique || !technique->IsValid())
				continue;

			D3DX11_TECHNIQUE_DESC techDesc;
			if (FAILED(technique->GetDesc(&techDesc)))
				continue;

			std::string key;
			if (isNamedGroup) {
				key = std::string(groupDesc.Name);
			} else {
				std::string techName = techDesc.Name ? std::string(techDesc.Name) : ("technique" + std::to_string(t));

				// ENB convention: numbered follow-up techniques (Name1, Name2, ...) belong to the base technique (Name)
				// FO4: a technique with its own UIName can be selected, so it is a base even when its name ends in a number,
				// and a follow-up belongs to the longest base name it extends (Blur2 owns Blur21).
				key = techName;
				if (GetTechniqueAnnotation(technique, "UIName").empty()) {
					std::string baseName = techName;
					while (baseName.size() > 1 && std::isdigit(static_cast<unsigned char>(baseName.back()))) {
						baseName.pop_back();
						if (techniques.contains(baseName)) {
							key = baseName;
							break;
						}
					}
				}
			}

			TechniqueInfo info;
			info.technique.copy_from(technique);
			info.renderTargetName = GetTechniqueAnnotation(technique, "RenderTarget");
			// FO4: a technique draws by name only to ENB's RenderTarget* side targets; with another name
			// (TextureBloom, TextureLens) it is an ordinary colour pass, reported once here.
			if (!info.renderTargetName.empty() && !(info.renderTargetName.starts_with("RenderTarget") && GetCachedCommonTexture(info.renderTargetName))) {
				warnings.push_back(std::format("{} technique {} names unsupported RenderTarget {}. It draws to the regular output.",
					GetName(), techDesc.Name ? techDesc.Name : "", info.renderTargetName));
				L->warn("[EFFECTS11] {}", warnings.back());
				info.renderTargetName.clear();
			}
			info.passCount = techDesc.Passes;
			const bool namedInput = !info.renderTargetName.empty() && variables.contains(info.renderTargetName);

			for (int bi = 0; bi < 16; ++bi) {
				std::string bindVal = GetTechniqueAnnotation(technique, "UIBinding" + std::to_string(bi));
				if (!bindVal.empty())
					info.bindings.push_back({ bindVal, false });
				std::string invVal = GetTechniqueAnnotation(technique, "UIInvBinding" + std::to_string(bi));
				if (!invVal.empty())
					info.bindings.push_back({ invVal, true });
			}

			// Cache failures at reflection time. Only active techniques need to draw.
			for (UINT p = 0; p < info.passCount; ++p) {
				bool inherits = false, dual = false;
				D3DX11_STATE_BLOCK_MASK mask{};
				auto* pass = technique->GetPassByIndex(p);
				const auto reason = CheckPassOutput(pass, inherits, dual, mask);
				if (dual)
					secondColor.insert(pass);
				usesBlendState |= mask.OMBlendState != 0 || dual;
				changesRenderState |= mask.OMBlendState || mask.OMDepthStencilState || mask.RSRasterizerState;
				usesInheritance |= inherits;
				// A binding can skip the preceding technique, changing the inherited shader.
				if (namedInput && (inherits || PassReadsResource(technique->GetPassByIndex(p), info.renderTargetName.c_str()))) {
					if (info.readsTarget.empty())
						info.readsTarget.resize(info.passCount);
					info.readsTarget[p] = true;
				}
				const bool first = (inherits || (dual && !mask.OMBlendState)) && p == 0;
				if (!reason && !first)
					continue;
				const bool needsPrevious = !reason;
				auto message = std::format("{} technique {} pass {}. {}", GetName(), techDesc.Name ? techDesc.Name : key, p,
					reason ? reason : "No earlier pass supplied the inherited shader or blend state.");
				passChecks.insert_or_assign(technique, PassCheck{ std::move(message), needsPrevious });
				if (reason)
					break;
			}
			techniques[key].push_back(std::move(info));
		}
	}
}

void Effect::LoadUITechniques()
{
	uiTechniques.clear();
	selectedTechniqueIndex = defaultTechniqueIndex = 0;

	D3DX11_EFFECT_DESC effectDesc;
	if (FAILED(effect->GetDesc(&effectDesc)))
		return;

	ENBExtender::LoadTechniqueDropdownMetadata(*this);

	uint32_t defaultIndex = 0;

	for (UINT g = 0; g < effectDesc.Groups; ++g) {
		auto group = effect->GetGroupByIndex(g);
		if (!group || !group->IsValid())
			continue;

		D3DX11_GROUP_DESC groupDesc;
		if (FAILED(group->GetDesc(&groupDesc)))
			continue;

		bool isNamedGroup = groupDesc.Name && groupDesc.Name[0];

		if (isNamedGroup) {
			std::string uiName = GetGroupAnnotation(group, "UIName");
			if (uiName.empty())
				continue;

			std::string isDefault = GetGroupAnnotation(group, "UIDefault");
			if (!isDefault.empty() && isDefault != "0" && isDefault != "false")
				defaultIndex = static_cast<uint32_t>(uiTechniques.size());

			uiTechniques.push_back({ std::string(groupDesc.Name), uiName });
		} else {
			for (UINT t = 0; t < groupDesc.Techniques; ++t) {
				auto technique = group->GetTechniqueByIndex(t);
				if (!technique || !technique->IsValid())
					continue;

				D3DX11_TECHNIQUE_DESC techDesc;
				if (FAILED(technique->GetDesc(&techDesc)))
					continue;

				std::string uiName = GetTechniqueAnnotation(technique, "UIName");
				if (uiName.empty())
					continue;

				std::string techName = techDesc.Name ? std::string(techDesc.Name) : "";

				std::string isDefault = GetTechniqueAnnotation(technique, "UIDefault");
				if (!isDefault.empty() && isDefault != "0" && isDefault != "false")
					defaultIndex = static_cast<uint32_t>(uiTechniques.size());

				uiTechniques.push_back({ techName, uiName });
			}
		}
	}

	// FO4: lens technique zero draws nothing, even with EnableLens on. Keep real techniques
	// one-based on disk and preserve the existing fallback for a shader without UI annotations.
	if (SupportsNoTechnique() && !techniques.empty()) {
		if (uiTechniques.empty()) {
			const auto& name = techniques.begin()->first;
			uiTechniques.push_back({ name, name });
		}
		uiTechniques.insert(uiTechniques.begin(), UITechnique{ "", "None" });
		++defaultIndex;
	}

	if (defaultIndex < uiTechniques.size())
		selectedTechniqueIndex = defaultTechniqueIndex = defaultIndex;
}

TextureManager::Texture* Effect::GetRenderTarget(const std::string& renderTargetName, TextureManager::Texture* fallback)
{
	auto it = effectTextureCache.find(renderTargetName);
	if (it != effectTextureCache.end() && it->second.rtv)
		return &it->second;

	auto* texture = GetCachedCommonTexture(renderTargetName);
	return texture && texture->rtv ? texture : fallback;
}

ID3D11ShaderResourceView* Effect::CopyPassInput(const TextureManager::Texture& input)
{
	// Keep both named targets intact. Other passes can sample either one explicitly.
	D3D11_TEXTURE2D_DESC src{}, dst{};
	input.texture->GetDesc(&src);
	if (passInputCopy.texture)
		passInputCopy.texture->GetDesc(&dst);
	if (src.Width != dst.Width || src.Height != dst.Height || src.Format != dst.Format)
		passInputCopy = TextureManager::CreateTexture(src.Width, src.Height, src.Format, "Effects11::PassInput");

	cs::engine::GetImmediateContext()->CopyResource(passInputCopy.texture.get(), input.texture.get());
	return passInputCopy.srv.get();
}

void Effect::LoadUIVariables()
{
	D3DX11_EFFECT_DESC effectDesc;
	if (FAILED(effect->GetDesc(&effectDesc)))
		return;

	uiVariables.clear();

	std::vector<std::string> groupStack;

	for (UINT i = 0; i < effectDesc.GlobalVariables; ++i) {
		auto variable = effect->GetVariableByIndex(i);
		if (!variable || !variable->IsValid())
			continue;

		D3DX11_EFFECT_VARIABLE_DESC varDesc;
		if (FAILED(variable->GetDesc(&varDesc)))
			continue;

		D3DX11_EFFECT_TYPE_DESC typeDesc;
		auto effectType = variable->GetType();
		if (FAILED(effectType->GetDesc(&typeDesc)))
			continue;

		if (typeDesc.Class == D3D_SVC_OBJECT && typeDesc.Type == D3D_SVT_STRING) {
			ENBExtender::ProcessExtenderStringVariable(variable, varDesc, groupStack, *this);
			continue;
		}

		auto externBinding = GetUIAnnotation(variable, "ExternBinding");
		if (!externBinding.empty()) {
			ExternBindingInfo eb;
			eb.bindingName = externBinding;
			eb.variable.copy_from(variable);
			externBindings.push_back(std::move(eb));
			continue;
		}

		UIVariable uiVar = {};
		if (ENBExtender::CreateUIVariable(uiVar, variable, varDesc, typeDesc, groupStack, *this)) {
			LoadUIVariableValue(uiVar);
			CaptureDefaultValue(uiVar);
			uiVariables.push_back(std::move(uiVar));
		}
	}

	ENBExtender::InsertUIDefines(*this);

	L->info("[EFFECTS11] Loaded {} UI variables for effect '{}'", uiVariables.size(), GetName());
}

static std::string ReadAnnotationValue(ID3DX11EffectVariable* annotation)
{
	if (!annotation || !annotation->IsValid())
		return "";

	auto stringVar = annotation->AsString();
	if (stringVar && stringVar->IsValid()) {
		LPCSTR value = nullptr;
		if (SUCCEEDED(stringVar->GetString(&value)) && value)
			return std::string(value);
	}

	auto scalarVar = annotation->AsScalar();
	if (scalarVar && scalarVar->IsValid()) {
		auto annType = annotation->GetType();
		D3DX11_EFFECT_TYPE_DESC typeDesc;
		if (annType && SUCCEEDED(annType->GetDesc(&typeDesc))) {
			switch (typeDesc.Type) {
			case D3D_SVT_INT:
				{
					int v;
					if (SUCCEEDED(scalarVar->GetInt(&v)))
						return std::to_string(v);
					break;
				}
			case D3D_SVT_FLOAT:
				{
					float v;
					if (SUCCEEDED(scalarVar->GetFloat(&v)))
						return std::to_string(v);
					break;
				}
			case D3D_SVT_BOOL:
				{
					bool v;
					if (SUCCEEDED(scalarVar->GetBool(&v)))
						return std::to_string(v ? 1 : 0);
					break;
				}
			default:
				break;
			}
		}
		int intValue;
		if (SUCCEEDED(scalarVar->GetInt(&intValue)))
			return std::to_string(intValue);
	}
	return "";
}

// Prefer an exact annotation. Some older presets mix case in the UI
// metadata. Keep resource names and technique bindings case-sensitive.
template <class Desc>
static std::string ReadUIAnnotation(auto* owner, const std::string& name, bool allowFallback)
{
	if (!owner)
		return {};
	auto value = ReadAnnotationValue(owner->GetAnnotationByName(name.c_str()));
	if (!value.empty() || !allowFallback)
		return value;

	Desc desc{};
	if (FAILED(owner->GetDesc(&desc)))
		return {};
	for (UINT i = 0; i < desc.Annotations; ++i) {
		auto ann = owner->GetAnnotationByIndex(i);
		D3DX11_EFFECT_VARIABLE_DESC field{};
		if (ann && ann->IsValid() && SUCCEEDED(ann->GetDesc(&field)) && field.Name && _stricmp(field.Name, name.c_str()) == 0)
			return ReadAnnotationValue(ann);
	}
	return {};
}

std::string Effect::GetUIAnnotation(ID3DX11EffectVariable* variable, const std::string& annotationName)
{
	return ReadUIAnnotation<D3DX11_EFFECT_VARIABLE_DESC>(variable, annotationName, true);
}

std::string Effect::GetTechniqueAnnotation(ID3DX11EffectTechnique* technique, const std::string& annotationName)
{
	const bool ui = annotationName == "UIName" || annotationName == "UIDefault" || annotationName.starts_with("UIDropdown");
	return ReadUIAnnotation<D3DX11_TECHNIQUE_DESC>(technique, annotationName, ui);
}

std::string Effect::GetGroupAnnotation(ID3DX11EffectGroup* group, const std::string& annotationName)
{
	return ReadUIAnnotation<D3DX11_GROUP_DESC>(group, annotationName, true);
}

bool Effect::IsPerComponentVector(const UIVariable& uiVar)
{
	return (uiVar.type == UIVariableType::Float2 || uiVar.type == UIVariableType::Float3 || uiVar.type == UIVariableType::Float4) &&
	       uiVar.widgetType != UIWidgetType::Color;
}

int Effect::GetComponentCount(UIVariableType type)
{
	return type == UIVariableType::Float ? 1 : type == UIVariableType::Float2 ? 2 :
	                                       type == UIVariableType::Float3     ? 3 :
	                                                                            4;
}

std::string Effect::GetVariableIniKey(const UIVariable& uiVar)
{
	if (!uiVar.uniqueName.empty())
		return uiVar.uniqueName;
	return uiVar.group.empty() ? uiVar.displayName : uiVar.group + "." + uiVar.displayName;
}

std::string Effect::NormalizeIniKey(std::string_view key)
{
	std::string normalized;
	normalized.reserve(key.size());
	for (size_t i = 0; i < key.size(); ++i) {
		if (key[i] == '.') {
			normalized.resize(normalized.find_last_not_of(" \t") + 1);
			normalized += '.';
			while (i + 1 < key.size() && (key[i + 1] == ' ' || key[i + 1] == '\t'))
				++i;
		} else {
			normalized += static_cast<char>(std::toupper(static_cast<unsigned char>(key[i])));
		}
	}
	return normalized;
}

void Effect::LoadUIVariableValue(UIVariable& uiVar)
{
	switch (uiVar.type) {
	case UIVariableType::Float:
		uiVar.effectVariable->AsScalar()->GetFloat(&uiVar.floatValue);
		break;
	case UIVariableType::Int:
		uiVar.effectVariable->AsScalar()->GetInt(&uiVar.intValue);
		break;
	case UIVariableType::Bool:
		uiVar.effectVariable->AsScalar()->GetBool(&uiVar.boolValue);
		break;
	case UIVariableType::Float2:
	case UIVariableType::Float3:
	case UIVariableType::Float4:
		uiVar.effectVariable->AsVector()->GetFloatVector(uiVar.vectorValue);
		break;
	}
}

void Effect::LoadVariableFromString(UIVariable& uiVar, const std::string& value)
{
	try {
		switch (uiVar.type) {
		case UIVariableType::Float:
			{
				const float number = std::stof(value);
				if (!std::isfinite(number))
					return;
				uiVar.floatValue = number;
				if (uiVar.effectVariable)
					uiVar.effectVariable->AsScalar()->SetFloat(number);
			}
			break;
		case UIVariableType::Int:
			if (auto number = ParseControlInteger(value)) {
				uiVar.intValue = *number;
				if (uiVar.effectVariable)
					uiVar.effectVariable->AsScalar()->SetInt(uiVar.intValue);
			}
			break;
		case UIVariableType::Bool:
			{
				std::string lowerValue = value;
				std::transform(lowerValue.begin(), lowerValue.end(), lowerValue.begin(), ::tolower);
				if (lowerValue == "true" || lowerValue == "1" || lowerValue == "yes" || lowerValue == "on")
					uiVar.boolValue = true;
				else if (lowerValue == "false" || lowerValue == "0" || lowerValue == "no" || lowerValue == "off")
					uiVar.boolValue = false;
				else
					uiVar.boolValue = std::stoi(value) != 0;
				if (uiVar.effectVariable)
					uiVar.effectVariable->AsScalar()->SetBool(uiVar.boolValue);
			}
			break;
		case UIVariableType::Float2:
		case UIVariableType::Float3:
		case UIVariableType::Float4:
			{
				std::istringstream ss(value);
				auto components = std::to_array(uiVar.vectorValue);
				for (int i = 0; i < GetComponentCount(uiVar.type); ++i) {
					ss >> std::ws;
					if (ss.eof())
						break;
					if (!(ss >> components[i]) || !std::isfinite(components[i]))
						return;
					ss >> std::ws;
					if (ss.peek() == ',')
						ss.get();
				}
				std::ranges::copy(components, uiVar.vectorValue);
				if (uiVar.effectVariable)
					uiVar.effectVariable->AsVector()->SetFloatVector(uiVar.vectorValue);
			}
			break;
		}
	} catch (const std::exception& e) {
		L->warn("[EFFECTS11] Failed to parse value '{}' for variable '{}': {}", value, uiVar.name, e.what());
	}
}

void Effect::UpdateUIVariables()
{
	for (auto& uiVar : uiVariables) {
		if (!uiVar.effectVariable || !IsFinite(uiVar))
			continue;

		switch (uiVar.type) {
		case UIVariableType::Float:
			uiVar.effectVariable->AsScalar()->SetFloat(uiVar.floatValue);
			break;
		case UIVariableType::Int:
			uiVar.effectVariable->AsScalar()->SetInt(uiVar.intValue);
			break;
		case UIVariableType::Bool:
			uiVar.effectVariable->AsScalar()->SetBool(uiVar.boolValue);
			break;
		case UIVariableType::Float2:
		case UIVariableType::Float3:
		case UIVariableType::Float4:
			uiVar.effectVariable->AsVector()->SetFloatVector(uiVar.vectorValue);
			break;
		}
	}
}

void Effect::RenderImGui()
{
}

void Effect::EnumerateAllVariables()
{
	D3DX11_EFFECT_DESC effectDesc;
	if (FAILED(effect->GetDesc(&effectDesc)))
		return;

	variables.clear();

	for (UINT i = 0; i < effectDesc.GlobalVariables; ++i) {
		auto variable = effect->GetVariableByIndex(i);
		if (!variable || !variable->IsValid())
			continue;

		D3DX11_EFFECT_VARIABLE_DESC varDesc;
		if (FAILED(variable->GetDesc(&varDesc)))
			continue;

		variables[varDesc.Name].copy_from(variable);
	}
}

ID3DX11EffectVariable* Effect::GetCachedVariable(const std::string& name)
{
	if (!effect)
		return nullptr;

	auto it = variableCache.find(name);
	if (it != variableCache.end())
		return it->second;

	auto variable = effect->GetVariableByName(name.c_str());
	variableCache[name] = variable;
	return variable;
}

TextureManager::Texture* Effect::GetCachedCommonTexture(const std::string& name)
{
	auto it = commonTexturePointerCache.find(name);
	if (it != commonTexturePointerCache.end())
		return it->second;

	auto* texture = TextureManager::GetSingleton().GetCommonTexture(name);
	commonTexturePointerCache[name] = texture;
	return texture;
}

void Effect::ClearVariableCache()
{
	variableCache.clear();
	commonTexturePointerCache.clear();
	rtvDimensionCache.clear();
	positionLayoutCache.clear();
	passChecks.clear();
	secondColor.clear();
	usesBlendState = false;
	changesRenderState = false;
	usesInheritance = false;
}

bool Effect::SetShaderResourceVariable(const std::string& variableName, ID3D11ShaderResourceView* resource)
{
	if (HasCustomTexture(variableName))
		return false;
	auto variable = GetCachedVariable(variableName);
	if (variable) {
		auto srVar = variable->AsShaderResource();
		if (srVar && srVar->IsValid()) {
			srVar->SetResource(resource);
			return true;
		}
	}
	return false;
}

bool Effect::SetShaderResourceVariable(ID3DX11Effect* effect, const std::string& variableName, ID3D11ShaderResourceView* resource)
{
	if (!effect)
		return false;

	auto variable = effect->GetVariableByName(variableName.c_str())->AsShaderResource();
	if (variable && variable->IsValid()) {
		variable->SetResource(resource);
		return true;
	}
	return false;
}

bool Effect::SetVectorVariable(ID3DX11Effect* effect, const std::string& variableName, const void* data, uint32_t size)
{
	if (!effect)
		return false;

	auto variable = effect->GetVariableByName(variableName.c_str());
	if (variable && variable->IsValid()) {
		variable->SetRawValue(data, 0, size);
		return true;
	}
	return false;
}

bool Effect::SetVectorVariable(const std::string& variableName, const void* data, uint32_t size)
{
	auto variable = GetCachedVariable(variableName);
	if (variable && variable->IsValid()) {
		variable->SetRawValue(data, 0, size);
		return true;
	}
	return false;
}

TextureManager::Texture Effect::CreateTexture(uint32_t width, uint32_t height, DXGI_FORMAT format, const std::string& debugName)
{
	return TextureManager::CreateTexture(width, height, format, debugName);
}

std::string Effect::GetSelectedTechnique() const
{
	if (selectedTechniqueIndex < uiTechniques.size())
		return uiTechniques[selectedTechniqueIndex].techniqueName;
	if (!techniques.empty())
		return techniques.begin()->first;
	return "";
}

void Effect::UpdateExternBindings()
{
	if (externBindings.empty())
		return;

	// FO4: no cached per-frame buffer; the captured world camera is packed into the same column-vector layout.
	const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
	if (!camera)
		return;
	const auto fb = cs::render::PackFrameData(*camera, { 1, 1 }, { 1, 1 }, 0);
	auto invView = fb.CameraViewInverse;
	auto wvp = fb.CameraViewProj;
	auto invWvp = fb.CameraViewProjInverse;

	for (auto& eb : externBindings) {
		if (!eb.variable)
			continue;
		auto* vec = eb.variable->AsVector();
		if (!vec || !vec->IsValid())
			continue;

		if (eb.bindingName == "InvCamRotMatColumn0")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invView.m[0]));
		else if (eb.bindingName == "InvCamRotMatColumn1")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invView.m[1]));
		else if (eb.bindingName == "InvCamRotMatColumn2")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invView.m[2]));
		else if (eb.bindingName == "WVPMatColumn0")
			vec->SetFloatVector(reinterpret_cast<const float*>(&wvp.m[0]));
		else if (eb.bindingName == "WVPMatColumn1")
			vec->SetFloatVector(reinterpret_cast<const float*>(&wvp.m[1]));
		else if (eb.bindingName == "WVPMatColumn2")
			vec->SetFloatVector(reinterpret_cast<const float*>(&wvp.m[2]));
		else if (eb.bindingName == "WVPMatColumn3")
			vec->SetFloatVector(reinterpret_cast<const float*>(&wvp.m[3]));
		else if (eb.bindingName == "InvWVPMatColumn0")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invWvp.m[0]));
		else if (eb.bindingName == "InvWVPMatColumn1")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invWvp.m[1]));
		else if (eb.bindingName == "InvWVPMatColumn2")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invWvp.m[2]));
		else if (eb.bindingName == "InvWVPMatColumn3")
			vec->SetFloatVector(reinterpret_cast<const float*>(&invWvp.m[3]));
	}
}

const char* Effect::PassError(ID3DX11EffectTechnique* a_technique, bool a_hasPrevious) const
{
	if (!passChecks.empty()) {
		const auto check = passChecks.find(a_technique);
		if (check != passChecks.end() && (!check->second.needsPrevious || !a_hasPrevious))
			return check->second.message.c_str();
	}
	return nullptr;
}

bool Effect::RenderPasses(PassSequence& a_sequence, ID3DX11EffectTechnique* technique, const TextureManager::Texture& output, uint32_t passOffset, const TechniqueInfo* info)
{
	auto* outputRTV = output.rtv.get();
	if (!technique || !outputRTV || !effect)
		return false;

	D3DX11_TECHNIQUE_DESC techDesc;
	if (FAILED(technique->GetDesc(&techDesc)) || !techDesc.Passes)
		return false;
	if (PassError(technique, passOffset != 0))
		return false;

	auto context = cs::engine::GetImmediateContext();

	context->OMSetRenderTargets(1, &outputRTV, nullptr);

	uint32_t outputWidth = 0, outputHeight = 0;

	// FO4: a change of scene size recreates the full-size textures, so the sizes remembered for their old views are dropped.
	if (const auto generation = TextureManager::GetSingleton().GetSceneSizeGeneration(); generation != sceneSizeGeneration) {
		sceneSizeGeneration = generation;
		rtvDimensionCache.clear();
	}

	auto cacheIt = rtvDimensionCache.find(outputRTV);
	if (cacheIt != rtvDimensionCache.end()) {
		outputWidth = cacheIt->second.first;
		outputHeight = cacheIt->second.second;
	} else {
		winrt::com_ptr<ID3D11Resource> outputResource;
		outputRTV->GetResource(outputResource.put());
		winrt::com_ptr<ID3D11Texture2D> outputTexture;
		if (outputResource) {
			outputResource.try_as(outputTexture);
			if (outputTexture) {
				D3D11_TEXTURE2D_DESC outputDesc;
				outputTexture->GetDesc(&outputDesc);
				outputWidth = outputDesc.Width;
				outputHeight = outputDesc.Height;
			}
		}
		rtvDimensionCache[outputRTV] = { outputWidth, outputHeight };
	}

	if (outputWidth == 0 || outputHeight == 0)
		return false;

	float aspect = static_cast<float>(outputWidth) / static_cast<float>(outputHeight);
	float screenSize[4] = { static_cast<float>(outputWidth), 1.0f / outputWidth, aspect, 1.0f / aspect };
	SetVectorVariable("ScreenSize", screenSize, sizeof(screenSize));

	D3D11_VIEWPORT viewport = {};
	viewport.Width = static_cast<float>(outputWidth);
	viewport.Height = static_cast<float>(outputHeight);
	viewport.MaxDepth = 1.0f;
	context->RSSetViewports(1, &viewport);
	// The isolated context starts with an empty scissor. A preset rasterizer
	// can enable it, including on a differently sized follow-up target.
	if (changesRenderState) {
		const D3D11_RECT rect{ 0, 0, static_cast<LONG>(outputWidth), static_cast<LONG>(outputHeight) };
		context->RSSetScissorRects(1, &rect);
	}

	// FO4: stock REACTOR's quad vertex shaders take SV_POSITION as their input, which the shared POSITION layout cannot feed. Such a
	// pass gets the same quad under that semantic, and the shared layout is put back afterwards.
	auto layouts = positionLayoutCache.find(technique);
	if (layouts == positionLayoutCache.end()) {
		// Publish only a complete set. A null entry means the shared layout is valid.
		std::vector<winrt::com_ptr<ID3D11InputLayout>> pending(techDesc.Passes);
		for (UINT p = 0; p < techDesc.Passes; p++) {
			auto* pass = technique->GetPassByIndex(p);
			D3DX11_PASS_DESC passDesc{};
			D3DX11_PASS_SHADER_DESC vertex{};
			D3DX11_EFFECT_SHADER_DESC shader{};
			if (FAILED(pass->GetDesc(&passDesc)) || FAILED(pass->GetVertexShaderDesc(&vertex)) || !vertex.pShaderVariable ||
				FAILED(vertex.pShaderVariable->GetShaderDesc(vertex.ShaderIndex, &shader)))
				continue;
			for (UINT i = 0; i < shader.NumInputSignatureEntries; ++i) {
				D3D11_SIGNATURE_PARAMETER_DESC input{};
				if (FAILED(vertex.pShaderVariable->GetInputSignatureElementDesc(vertex.ShaderIndex, i, &input)) || _stricmp(input.SemanticName, "SV_POSITION") != 0)
					continue;
				const D3D11_INPUT_ELEMENT_DESC elements[] = {
					{ "SV_POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
					{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }
				};
				const auto hr = cs::engine::GetDevice()->CreateInputLayout(elements, 2, passDesc.pIAInputSignature, passDesc.IAInputSignatureSize, pending[p].put());
				if (FAILED(hr))
					throw std::runtime_error(std::format("{} pass {} could not create its SV_POSITION layout (0x{:08X}).",
						GetName(), p, static_cast<uint32_t>(hr)));
				break;
			}
		}
		layouts = positionLayoutCache.emplace(technique, std::move(pending)).first;
	}
	const auto& positionLayouts = layouts->second;
	const bool swapLayout = a_sequence.layout || std::any_of(positionLayouts.begin(), positionLayouts.end(), [](const auto& a_layout) { return a_layout != nullptr; });
	winrt::com_ptr<ID3D11InputLayout> sharedLayout;
	if (swapLayout)
		context->IAGetInputLayout(sharedLayout.put());

	// Only redirect an actual alias. A custom binding under the same name may point elsewhere.
	ID3DX11EffectShaderResourceVariable* alias = nullptr;
	winrt::com_ptr<ID3D11ShaderResourceView> original;
	if (info && !info->readsTarget.empty()) {
		auto* variable = GetCachedVariable(info->renderTargetName);
		auto* srv = variable ? variable->AsShaderResource() : nullptr;
		if (srv && srv->IsValid() && SUCCEEDED(srv->GetResource(original.put())) && original) {
			winrt::com_ptr<ID3D11Resource> resource;
			original->GetResource(resource.put());
			if (resource.get() == output.texture.get())
				alias = srv;
		}
	}

	const REX::TScopeExit restoreLayout{ [&] {
		if (swapLayout)
			context->IASetInputLayout(sharedLayout.get());
	} };
	for (UINT p = 0; p < techDesc.Passes; ++p) {
		auto* pass = technique->GetPassByIndex(p);
		if (!pass || !pass->IsValid())
			return false;
		const cs::render::annotation::ScopedEvent event{
			std::format("Effects11::{}::{} Pass {}", GetName(), techDesc.Name ? techDesc.Name : "Unnamed", passOffset + p)
		};
		const bool snapshot = alias && info->readsTarget[p];
		if (snapshot) {
			context->OMSetRenderTargets(0, nullptr, nullptr);
			auto* copy = CopyPassInput(output);
			context->OMSetRenderTargets(1, &outputRTV, nullptr);
			if (!copy || FAILED(alias->SetResource(copy)))
				return false;
		}
		const REX::TScopeExit restore{ [&] {
			if (snapshot)
				alias->SetResource(original.get());
		} };
		if (!a_sequence.Apply(context, pass, positionLayouts[p].get(), usesInheritance))
			return false;
		// FX11 exposes the sample mask in the pass desc, but only the applied
		// blend state tells us whether RTV 0 accepts any colour writes.
		if (usesBlendState) {
			winrt::com_ptr<ID3D11BlendState> blend;
			UINT samples{};
			context->OMGetBlendState(blend.put(), nullptr, &samples);
			if (!(samples & 1))
				return false;
			// SV_Target1 is legal on a single RTV only as a second blend source.
			const bool dual = !secondColor.empty() && secondColor.contains(a_sequence.pixel);
			if (blend) {
				D3D11_BLEND_DESC desc{};
				blend->GetDesc(&desc);
				if (!desc.RenderTarget[0].RenderTargetWriteMask || dual != UsesSecondColor(desc.RenderTarget[0]))
					return false;
			} else if (dual) {
				return false;
			}
		}
		if (swapLayout)
			context->IASetInputLayout(a_sequence.layout ? a_sequence.layout : sharedLayout.get());
		context->Draw(4, 0);
	}
	return true;
}
