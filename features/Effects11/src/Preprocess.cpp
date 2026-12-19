#include "Preprocess.h"
#include "Utils/CSSha256.h"

#include <d3dcompiler.h>
#include <winrt/base.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <fstream>
#include <memory>

#include <stdexcept>

namespace cs::features::effects
{
	namespace
	{
		namespace fs = std::filesystem;

		std::string_view Trim(std::string_view text)
		{
			const auto first = text.find_first_not_of(" \t\r\n");
			if (first == text.npos)
				return {};
			return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
		}

		bool Ident(char c)
		{
			return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
		}

		std::string Symbol(std::string_view text)
		{
			text = Trim(text);
			if (text.empty() || (text.front() >= '0' && text.front() <= '9') || !std::ranges::all_of(text, Ident))
				throw std::runtime_error("Invalid ENB preprocessor symbol.");
			return std::string(text);
		}

		std::string Annotation(std::string_view list, std::string_view key)
		{
			while (!list.empty()) {
				const auto end = list.find(';');
				const auto item = Trim(list.substr(0, end));
				const auto eq = item.find('=');
				if (eq != item.npos) {
					auto field = Trim(item.substr(0, eq));
					const auto name = field.substr(field.find_last_of(" \t") + 1);
					if (name.size() == key.size() && _strnicmp(name.data(), key.data(), key.size()) == 0) {
						auto value = Trim(item.substr(eq + 1));
						if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
							value = value.substr(1, value.size() - 2);
						return std::string(Trim(value));
					}
				}
				if (end == list.npos)
					break;
				list.remove_prefix(end + 1);
			}
			return {};
		}

		// Only a scalar literal read from the INI may become shader source.
		std::string Literal(std::string_view type, std::string_view value)
		{
			value = Trim(value);
			if (type == "bool") {
				if (auto flag = Ini::ParseFlag(std::string(value)))
					return *flag ? "1" : "0";
			} else if (!value.empty()) {
				if (type == "float" && (value.ends_with('f') || value.ends_with('F')))
					value.remove_suffix(1);
				const auto end = value.data() + value.size();
				if (type == "int") {
					int n{};
					const auto parsed = std::from_chars(value.data(), end, n);
					if (parsed.ec == std::errc{} && parsed.ptr == end)
						return std::to_string(n);
				} else if (type == "float") {
					float n{};
					const auto parsed = std::from_chars(value.data(), end, n);
					if (parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(n))
						return std::format("{}", n);
				}
			}
			throw std::runtime_error(std::format("Invalid {} value in #pragma uidefine.", type));
		}

		std::string Define(std::string_view args, const Ini& settings, const std::string& file)
		{
			const auto split = args.find_first_of(" \t");
			if (split == args.npos)
				throw std::runtime_error("Expected type and name in #pragma uidefine.");
			const auto type = args.substr(0, split);
			args = Trim(args.substr(split));
			const auto symbol = Symbol(args.substr(0, args.find_first_of("<=")));
			std::string_view annotations;
			const auto begin = args.find('<');
			if (begin != args.npos) {
				const auto end = args.rfind('>');
				if (end == args.npos || end < begin)
					throw std::runtime_error("Unterminated #pragma uidefine annotations.");
				annotations = args.substr(begin + 1, end - begin - 1);
				args.remove_prefix(end + 1);
			}
			const auto name = Annotation(annotations, "UIName");
			const auto group = Annotation(annotations, "UIGroup");
			auto key = Annotation(annotations, "UniqueName");
			if (key.empty())
				key = group.empty() ? name : group + "." + name;
			const auto eq = args.find('=');
			auto value = eq == args.npos ? std::string_view("0") : Trim(args.substr(eq + 1));
			if (value.ends_with(';'))
				value.remove_suffix(1);
			const auto stored = settings.Get(file, key);
			const auto literal = Literal(type, stored.empty() ? value : std::string_view(stored));
			auto result = std::format("#define {} {}\n", symbol, literal);
			// Reflection gives the editor the same widgets as ordinary FX variables. Disabled branches disappear.
			if (!name.empty())
				result += std::format("{} FO4Define_{} <{}> = {};\n", type, symbol, annotations, literal);
			return result;
		}

		// Some effects detect Night Eye by comparing the image-space fade amount.
		// Only expose it to those comparisons. ISHDR owns the actual fade, so
		// ordinary lerps must keep reading the neutral row from the host.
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

		// FXC leaves the # operator unexpanded. Preserve the macro's conditional scope and
		// let D3DPreprocess expand its arguments before quoting the surviving calls.
		std::string ExpandCalls(std::string_view source, bool effect)
		{
			constexpr std::string_view marker = "FO4Stringify";
			std::string result;
			result.reserve(source.size());
			bool quoted = false;
			bool fade = false;
			for (std::size_t i = 0; i < source.size();) {
				const char c = source[i];
				if (c == '"' && (i == 0 || source[i - 1] != '\\'))
					quoted = !quoted;
				if (effect && !quoted && c == 'P' && source.substr(i).starts_with("Params01")) {
					if (const auto end = FadeComparison(source, i)) {
						result += "FO4FadeAmount";
						fade = true;
						i = end;
						continue;
					}
				}
				if (quoted || !source.substr(i).starts_with(marker) || (i && Ident(source[i - 1]))) {
					result += source[i++];
					continue;
				}
				auto start = source.find_first_not_of(" \t", i + marker.size());
				if (start == source.npos || source[start] != '(') {
					result += source[i++];
					continue;
				}
				int depth = 1;
				i = ++start;
				for (; i < source.size() && depth; ++i)
					depth += (source[i] == '(') - (source[i] == ')');
				if (depth)
					throw std::runtime_error("Unterminated stringification macro.");
				result += '"';
				for (char ch : Trim(source.substr(start, i - start - 1))) {
					if (ch == '"' || ch == '\\')
						result += '\\';
					result += ch;
				}
				result += '"';
			}
			if (fade)
				result.insert(0, "float FO4FadeAmount;\n");
			return result;
		}

		class Includes final : public ID3DInclude
		{
		public:
			Includes(const fs::path& path, const Ini& settings) :
				_root(fs::canonical(path.parent_path())), _file(path.filename().string()), _settings(settings) {}

			std::string Convert(const fs::path& path)
			{
				std::ifstream stream(path, std::ios::binary);
				if (!stream)
					throw std::runtime_error("Cannot open " + path.string());
				// A KIEFX payload belongs to the Extender. Never scan it for HLSL directives.
				char signature[5]{};
				stream.read(signature, sizeof(signature));
				if (std::string_view(signature, sizeof(signature)) == "KIEFX")
					return "KIEFX";
				stream.clear();
				stream.seekg(0);
				std::string result;
				for (std::string line; std::getline(stream, line);) {
					if (line.starts_with("\xEF\xBB\xBF"))
						line.erase(0, 3);
					auto directive = Trim(line);
					if (!directive.starts_with('#')) {
						result += line + '\n';
						continue;
					}
					directive = Trim(directive.substr(1));
					if (directive.starts_with("pragma")) {
						while (Trim(line).ends_with('\\')) {
							line.erase(line.find_last_not_of(" \t\r"));
							std::string next;
							if (!std::getline(stream, next))
								break;
							line += next;
						}
						directive = Trim(Trim(Trim(line).substr(1)).substr(6));
						const auto open = directive.find('(');
						const auto close = directive.rfind(')');
						const auto verb = Trim(directive.substr(0, open));
						if (open != directive.npos && close != directive.npos && close > open) {
							const auto args = Trim(directive.substr(open + 1, close - open - 1));
							if (verb == "uidefine") {
								result += Define(args, _settings, _file);
								continue;
							}
							if (verb == "exists") {
								const auto comma = args.rfind(',');
								const auto name = Trim(args.substr(0, comma));
								if (comma == args.npos || name.size() < 3 || name.front() != '"' || name.back() != '"')
									throw std::runtime_error("Invalid #pragma exists.");
								const auto file = Resolve(_root, name.substr(1, name.size() - 2));
								result += std::format("#define {} {}\n", Symbol(args.substr(comma + 1)), fs::is_regular_file(file) ? 1 : 0);
								continue;
							}
						}
					} else if (directive.starts_with("define")) {
						auto def = Trim(directive.substr(6));
						const auto open = def.find('(');
						const auto close = def.find(')');
						if (open != def.npos && close != def.npos && close > open && def.substr(0, open).find_first_of(" \t") == def.npos) {
							auto arg = Trim(def.substr(open + 1, close - open - 1));
							auto body = Trim(def.substr(close + 1));
							if (!arg.empty() && body.starts_with('#') && Trim(body.substr(1)) == arg) {
								result += std::format("#define {} FO4Stringify({})\n", def.substr(0, close + 1), arg);
								continue;
							}
						}
					}
					result += line + '\n';
				}
				return result;
			}

			HRESULT STDMETHODCALLTYPE Open(D3D_INCLUDE_TYPE, LPCSTR name, LPCVOID parent, LPCVOID* data, UINT* bytes) override
			{
				try {
					if (_open.size() >= 32)
						throw std::runtime_error("Preset include nesting exceeds 32 levels.");
					const auto from = _open.find(parent);
					const auto folder = from == _open.end() ? _root : from->second->folder;
					auto path = Resolve(folder, name);
					if (!fs::is_regular_file(path))
						path = Resolve(_root, name);
					auto entry = std::make_unique<Source>();
					entry->folder = path.parent_path();
					entry->code = Convert(path);
					if (entry->code == "KIEFX") {
						encrypted = true;
						return E_FAIL;
					}
					if (entry->code.empty())
						entry->code = "\n";
					*data = entry->code.data();
					*bytes = static_cast<UINT>(entry->code.size());
					_open.emplace(*data, std::move(entry));
					return S_OK;
				} catch (const std::exception& e) {
					error = e.what();
					return E_FAIL;
				}
			}

			HRESULT STDMETHODCALLTYPE Close(LPCVOID data) override
			{
				_open.erase(data);
				return S_OK;
			}

			std::string error;
			bool encrypted = false;

		private:
			fs::path Resolve(const fs::path& folder, std::string_view name) const
			{
				while (name.starts_with('/') || name.starts_with('\\'))
					name.remove_prefix(1);
				const fs::path relative(name);
				if (relative.has_root_path() || relative.empty() || name.find(':') != name.npos)
					throw std::runtime_error("Expected a preset-relative include.");
				const auto path = fs::weakly_canonical(folder / relative);
				const auto local = path.lexically_relative(_root);
				if (local.empty() || *local.begin() == "..")
					throw std::runtime_error("Include outside the preset folder.");
				return path;
			}

			struct Source
			{
				fs::path folder;
				std::string code;
			};
			fs::path _root;
			std::string _file;
			const Ini& _settings;
			std::map<LPCVOID, std::unique_ptr<Source>> _open;
		};
	}

	std::optional<std::string> Preprocess(const std::filesystem::path& a_path, const Ini& a_settings, ColorCorrection a_correction, std::string& a_warning)
	{
		Includes includes(a_path, a_settings);
		auto source = includes.Convert(a_path);
		if (source.starts_with("KIEFX"))
			return std::nullopt;
		// REACTOR 1.8.0 references a missing, unused header. Other presets may
		// depend on definitions from it even when compilation would succeed.
		constexpr std::string_view directive = "#include \"Include/Blendmodes.fxh\"";
		const auto offset = source.find(directive);
		if (offset != source.npos && a_path.filename() == "enbeffect.fx") {
			sha256::Sha256Result digest{};
			std::uint64_t length{};
			if (sha256::Sha256ComputeFile(a_path, digest, length) &&
				sha256::Sha256ToHex(digest) == "841651d3082c39bb5ab70b35166321451a5a3264ffe0fe4b09145bf6cd75fdcb") {
				if (!std::filesystem::exists(a_path.parent_path() / "Include/Blendmodes.fxh")) {
					source.erase(offset, directive.size());
					a_warning = "Skipped the missing, unused Include/Blendmodes.fxh in REACTOR 1.8.0.";
				}
			}
		}
		std::vector<D3D_SHADER_MACRO> macros{
			{ "ENB_EXT_VER", "1" }, { "ENB_EXT_VER_MINOR", "6" }, { "ENB_EXT_VER_PATCH", "0" },
			{ "ENB_EXT_GRAFTING", "0" }, { "ENB_EXT_INV_CAM_ROT_MAT_AVAILABLE", "1" },
			{ "ENB_EXT_WVP_MAT_AVAILABLE", "1" }, { "ENB_EXT_INV_WVP_MAT_AVAILABLE", "1" }
		};
		if (a_correction.palette)
			macros.push_back({ "E_CC_PALETTE", "1" });
		if (a_correction.procedural)
			macros.push_back({ "E_CC_PROCEDURAL", "1" });
		macros.push_back({ nullptr, nullptr });
		winrt::com_ptr<ID3DBlob> output, errors;
		const auto hr = D3DPreprocess(source.data(), source.size(), a_path.string().c_str(), macros.data(), &includes, output.put(), errors.put());
		// The provider must compile the parent effect, including its own include tree.
		if (includes.encrypted)
			return std::nullopt;
		if (FAILED(hr))
			throw std::runtime_error(std::format("{} {} {}", a_path.filename().string(), includes.error,
				errors ? static_cast<const char*>(errors->GetBufferPointer()) : "Preprocessing failed."));
		std::string_view text(static_cast<const char*>(output->GetBufferPointer()), output->GetBufferSize());
		if (text.ends_with('\0'))
			text.remove_suffix(1);
		return ExpandCalls(text, a_path.filename() == "enbeffect.fx" && !text.contains("FO4FadeAmount"));
	}
}
