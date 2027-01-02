#include "Format/PbrJson.h"

#include "Utils/StringCompare.h"

// The encoder splices values into the author's text by position.
#define JSON_DIAGNOSTIC_POSITIONS 1
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

namespace cs::features::true_pbr
{
	namespace
	{
		using Json = nlohmann::ordered_json;  // unknown keys warn in file order

		constexpr std::string_view kRoot = "TruePBR";

		// Thrown by the readers and caught only at the decoder boundary.
		struct ShapeError
		{
			std::string message;
		};

		[[noreturn]] void Fail(const std::string& a_path, std::string_view a_shape)
		{
			throw ShapeError{ std::format("{} must be {}.", a_path, a_shape) };
		}

		// Text beyond the float range stays finite.
		float ToFloat(double a_value)
		{
			constexpr double max = std::numeric_limits<float>::max();
			return static_cast<float>(std::clamp(a_value, -max, max));
		}

		const Json& Object(const Json& a_value, const std::string& a_path)
		{
			if (!a_value.is_object())
				Fail(a_path, "an object");
			return a_value;
		}

		bool Bool(const Json& a_value, const std::string& a_path)
		{
			if (!a_value.is_boolean())
				Fail(a_path, "true or false");
			return a_value.get<bool>();
		}

		float Number(const Json& a_value, const std::string& a_path)
		{
			if (!a_value.is_number())
				Fail(a_path, "a number");
			return ToFloat(a_value.get<double>());
		}

		template <std::size_t N>
		std::array<float, N> Floats(const Json& a_value, const std::string& a_path)
		{
			if (!a_value.is_array() || a_value.size() != N || !std::ranges::all_of(a_value, &Json::is_number))
				Fail(a_path, std::format("an array of {} numbers", N));
			std::array<float, N> values{};
			for (std::size_t i = 0; i < N; ++i)
				values[i] = ToFloat(a_value[i].get<double>());
			return values;
		}

		std::uint64_t Integer(const Json& a_value, std::uint64_t a_max, const std::string& a_path)
		{
			const auto value = a_value.is_number() ? a_value.get<double>() : -1.0;
			if (value < 0 || value > static_cast<double>(a_max) || value != std::floor(value))
				Fail(a_path, std::format("an integer from 0 to {}", a_max));
			return static_cast<std::uint64_t>(value);
		}

		// The game accepts either separator; one form keeps records comparable.
		std::string TexturePath(const Json& a_value, const std::string& a_path)
		{
			if (!a_value.is_string())
				Fail(a_path, "a string");
			std::string path;
			for (const auto c : a_value.get_ref<const std::string&>()) {
				const auto separator = c == '/' || c == '\\';
				if (!separator || path.empty() || path.back() != '\\')
					path.push_back(separator ? '\\' : c);
			}
			return path;
		}

		using CommonReader = void (*)(PbrMaterial&, const Json&, const std::string&);

		template <auto Member>
		void ReadBool(PbrMaterial& a_material, const Json& a_value, const std::string& a_path)
		{
			a_material.*Member = Bool(a_value, a_path);
		}

		template <auto Member>
		void ReadNumber(PbrMaterial& a_material, const Json& a_value, const std::string& a_path)
		{
			a_material.*Member = Number(a_value, a_path);
		}

		template <auto Member>
		void ReadFloats(PbrMaterial& a_material, const Json& a_value, const std::string& a_path)
		{
			using Values = std::remove_cvref_t<decltype(a_material.*Member)>;
			a_material.*Member = Floats<std::tuple_size_v<Values>>(a_value, a_path);
		}

		template <std::uint32_t Bit>
		void ReadTile(PbrMaterial& a_material, const Json& a_value, const std::string& a_path)
		{
			a_material.tileFlags = Bool(a_value, a_path) ? a_material.tileFlags | Bit : a_material.tileFlags & ~Bit;
		}

		void ReadAlphaTestRef(PbrMaterial& a_material, const Json& a_value, const std::string& a_path)
		{
			a_material.alphaTestRef = static_cast<std::uint8_t>(Integer(a_value, 255, a_path));
		}

		// The engine's presets; "None" turns blending off and keeps the factors.
		void ReadBlendMode(PbrMaterial& a_material, const Json& a_value, const std::string& a_path)
		{
			struct Preset
			{
				std::string_view name;
				std::uint32_t source;
				std::uint32_t destination;
			};
			constexpr std::array kPresets{ Preset{ "Standard", 6, 7 }, Preset{ "Additive", 6, 0 }, Preset{ "Multiplicative", 4, 1 } };

			const auto name = a_value.is_string() ? a_value.get<std::string>() : std::string{};
			if (util::EqualsIgnoreCase(name, "None")) {
				a_material.alphaBlend = 0;
				return;
			}
			const auto preset = std::ranges::find_if(kPresets, [&](const Preset& a_preset) { return util::EqualsIgnoreCase(name, a_preset.name); });
			if (preset == kPresets.end())
				Fail(a_path, "None, Standard, Additive or Multiplicative");
			a_material.alphaBlend = 1;
			a_material.blendSource = preset->source;
			a_material.blendDestination = preset->destination;
		}

		struct CommonKey
		{
			std::string_view name;
			CommonReader read;
		};

		// The PBR copies of the vanilla fields ShaderDataSwap writes.
		constexpr std::array kCommonKeys{
			CommonKey{ "tileU", &ReadTile<2> },
			CommonKey{ "tileV", &ReadTile<1> },
			CommonKey{ "uvOffset", &ReadFloats<&PbrMaterial::uvOffset> },
			CommonKey{ "uvScale", &ReadFloats<&PbrMaterial::uvScale> },
			CommonKey{ "alpha", &ReadNumber<&PbrMaterial::alpha> },
			CommonKey{ "alphaBlendMode", &ReadBlendMode },
			CommonKey{ "alphaTest", &ReadBool<&PbrMaterial::alphaTest> },
			CommonKey{ "alphaTestRef", &ReadAlphaTestRef },
			CommonKey{ "refraction", &ReadBool<&PbrMaterial::refraction> },
			CommonKey{ "refractionFalloff", &ReadBool<&PbrMaterial::refractionFalloff> },
			CommonKey{ "refractionPower", &ReadNumber<&PbrMaterial::refractionPower> },
			CommonKey{ "modelSpaceNormals", &ReadBool<&PbrMaterial::modelSpaceNormals> },
			CommonKey{ "emissive", &ReadBool<&PbrMaterial::emitEnabled> },
			CommonKey{ "emissiveColor", &ReadFloats<&PbrMaterial::emittanceColor> },
			CommonKey{ "emissiveScale", &ReadNumber<&PbrMaterial::emittanceMult> },
			CommonKey{ "externalEmittance", &ReadBool<&PbrMaterial::externalEmittance> }
		};

		class Reader
		{
		public:
			explicit Reader(DecodedMaterial& a_decoded) noexcept :
				_decoded(a_decoded)
			{}

			void TruePbr(const Json& a_object)
			{
				for (const auto& [key, value] : Object(a_object, std::string(kRoot)).items()) {
					const auto path = std::format("{}.{}", kRoot, key);
					if (key == "version")
						_decoded.material.version = static_cast<std::uint32_t>(Integer(value, std::numeric_limits<std::uint32_t>::max(), path));
					else if (key == "common")
						Common(value, path);
					else if (key == "textures")
						Textures(value, path);
					else if (key == "features")
						Features(value, path);
					else if (key == "parameters")
						Parameters(value, {}, path);
					else
						_decoded.unknown.push_back(path);
				}
			}

		private:
			void Common(const Json& a_object, const std::string& a_path)
			{
				for (const auto& [key, value] : Object(a_object, a_path).items()) {
					const auto path = std::format("{}.{}", a_path, key);
					const auto found = std::ranges::find(kCommonKeys, key, &CommonKey::name);
					if (found == kCommonKeys.end())
						_decoded.unknown.push_back(path);
					else
						found->read(_decoded.material, value, path);
				}
			}

			void Textures(const Json& a_object, const std::string& a_path)
			{
				// The vanilla palette colors the vanilla base color alone.
				if (Object(a_object, a_path).contains("baseColor"))
					_decoded.material.textures[static_cast<std::size_t>(PbrTexture::kPalette)].clear();
				for (const auto& [key, value] : a_object.items()) {
					const auto path = std::format("{}.{}", a_path, key);
					const auto found = std::ranges::find(kTextureSlots, key, &PbrTextureSlot::name);
					if (found == kTextureSlots.end())
						_decoded.unknown.push_back(path);
					else
						_decoded.material.textures[static_cast<std::size_t>(found - kTextureSlots.begin())] = TexturePath(value, path);
				}
			}

			void Features(const Json& a_object, const std::string& a_path)
			{
				auto& flags = _decoded.material.featureFlags;
				for (const auto& [key, value] : Object(a_object, a_path).items()) {
					const auto path = std::format("{}.{}", a_path, key);
					const auto found = std::ranges::find(kFeatures, key, &PbrFeature::name);
					if (found == kFeatures.end())
						_decoded.unknown.push_back(path);
					else
						flags = Bool(value, path) ? flags | found->mask : flags & ~found->mask;
				}
			}

			void Parameters(const Json& a_object, std::string_view a_group, const std::string& a_path)
			{
				for (const auto& [key, value] : Object(a_object, a_path).items()) {
					const auto path = std::format("{}.{}", a_path, key);
					const auto found = std::ranges::find_if(kParameters, [&](const PbrParameter& a_parameter) {
						return a_parameter.group == a_group && a_parameter.name == key;
					});
					if (found != kParameters.end())
						Parameter(*found, value, path);
					else if (a_group.empty() && key == kFuzzRoughnessTextureKey)
						_decoded.material.fuzzRoughnessTexture = Bool(value, path);
					else if (a_group.empty() && std::ranges::contains(kParameters, key, &PbrParameter::group))
						Parameters(value, std::ranges::find(kParameters, key, &PbrParameter::group)->group, path);
					else
						_decoded.unknown.push_back(path);
				}
			}

			void Parameter(const PbrParameter& a_parameter, const Json& a_value, const std::string& a_path)
			{
				auto* first = _decoded.material.parameters.data() + ParameterOffset(a_parameter);
				if (a_parameter.count == 1) {
					*first = Number(a_value, a_path);
				} else {
					const auto values = Floats<3>(a_value, a_path);
					std::ranges::copy(values, first);
				}
			}

			DecodedMaterial& _decoded;
		};

		std::string SyntaxError(std::string_view a_text, std::size_t a_byte)
		{
			// nlohmann counts bytes read, so the offending byte is the last one.
			const auto at = std::min(a_byte == 0 ? 0 : a_byte - 1, a_text.size());
			const auto before = a_text.substr(0, at);
			const auto line = std::ranges::count(before, '\n') + 1;
			const auto lineStart = before.rfind('\n');
			const auto column = at - (lineStart == std::string_view::npos ? 0 : lineStart + 1) + 1;
			return std::format("JSON syntax error at line {}, column {}.", line, column);
		}

		// The engine parses up to the last '}'.
		std::string_view EngineText(std::string_view a_text)
		{
			const auto last = a_text.rfind('}');
			return last == std::string_view::npos ? a_text : a_text.substr(0, last + 1);
		}

		Json Parse(std::string_view a_text)
		{
			return Json::parse(a_text.begin(), a_text.end(), nullptr, true, true);
		}

		const Json* FindTruePbr(const Json& a_root)
		{
			if (!a_root.is_object())
				return nullptr;
			for (const auto& [key, value] : a_root.items()) {
				if (util::EqualsIgnoreCase(key, kRoot))
					return &value;
			}
			return nullptr;
		}

		// Shortest text that reads back as the same float.
		Json FloatJson(float a_value)
		{
			return Json::parse(std::format("{}", a_value));
		}

		// a_file with the switches and parameters edited since a_loaded.
		PbrMaterial WithEdits(PbrMaterial a_file, const PbrMaterial& a_loaded, const PbrMaterial& a_edited)
		{
			const auto switched = a_loaded.featureFlags ^ a_edited.featureFlags;
			a_file.featureFlags = (a_file.featureFlags & ~switched) | (a_edited.featureFlags & switched);
			for (const auto& parameter : kParameters) {
				const auto first = ParameterOffset(parameter);
				const auto edited = std::span(a_edited.parameters).subspan(first, parameter.count);
				if (!std::ranges::equal(edited, std::span(a_loaded.parameters).subspan(first, parameter.count)))
					std::ranges::copy(edited, a_file.parameters.begin() + first);
			}
			return a_file;
		}

		// The switches and parameters a_edited changes, nested as in the file.
		Json Changes(const PbrMaterial& a_current, const PbrMaterial& a_edited)
		{
			auto changes = Json::object();
			for (const auto& feature : kFeatures) {
				if ((a_current.featureFlags ^ a_edited.featureFlags) & feature.mask)
					changes["features"][std::string(feature.name)] = (a_edited.featureFlags & feature.mask) != 0;
			}
			for (const auto& parameter : kParameters) {
				const auto first = ParameterOffset(parameter);
				const auto edited = std::span(a_edited.parameters).subspan(first, parameter.count);
				if (std::ranges::equal(edited, std::span(a_current.parameters).subspan(first, parameter.count)))
					continue;
				auto& group = parameter.group.empty() ? changes["parameters"] : changes["parameters"][std::string(parameter.group)];
				auto& value = group[std::string(parameter.name)];
				if (parameter.count == 1) {
					value = FloatJson(edited[0]);
				} else {
					for (const auto component : edited)
						value.push_back(FloatJson(component));
				}
			}
			return changes;
		}

		struct Splice
		{
			std::size_t at;
			std::size_t length;
			std::string text;
		};

		// A new key follows the brace, so it never meets a trailing comment.
		void Merge(std::string_view a_text, const Json& a_target, const Json& a_changes, std::vector<Splice>& a_splices)
		{
			const auto open = a_target.start_pos() + 1;
			const auto indent = a_text.substr(open, a_text.find_first_not_of(" \t\r\n", open) - open);
			std::string added;
			for (const auto& [key, value] : a_changes.items()) {
				const auto found = a_target.find(key);
				if (found == a_target.end())
					added += std::format("{}{}: {},", indent, Json(key).dump(), value.dump());
				else if (value.is_object())
					Merge(a_text, *found, value, a_splices);
				else
					a_splices.push_back({ found->start_pos(), found->end_pos() - found->start_pos(), value.dump() });
			}
			if (added.empty())
				return;
			if (a_target.empty())
				added.pop_back();
			a_splices.push_back({ open, 0, std::move(added) });
		}
	}

	std::optional<DecodeResult> DecodeJsonMaterial(std::string_view a_text, const PbrMaterial& a_vanilla) noexcept
	{
		const auto text = EngineText(a_text);
		try {
			const auto root = Parse(text);
			const auto* object = FindTruePbr(root);
			if (!object)
				return std::nullopt;
			DecodedMaterial decoded{ a_vanilla, {} };
			Reader(decoded).TruePbr(*object);
			return decoded;
		} catch (const Json::parse_error& e) {
			return std::unexpected(SyntaxError(text, e.byte));
		} catch (const ShapeError& e) {
			return std::unexpected(e.message);
		} catch (const std::exception& e) {
			return std::unexpected(std::format("The TruePBR object cannot be read: {}", e.what()));
		}
	}

	std::expected<std::string, std::string> EncodeJsonMaterial(std::string_view a_text, const PbrMaterial& a_loaded, const PbrMaterial& a_edited)
	{
		const auto current = DecodeJsonMaterial(a_text, {});
		if (!current)
			return std::unexpected("The file has no TruePBR object.");
		if (!*current)
			return std::unexpected(current->error());

		const auto merged = WithEdits((*current)->material, a_loaded, a_edited);
		const auto root = Parse(EngineText(a_text));
		std::vector<Splice> splices;
		Merge(a_text, *FindTruePbr(root), Changes((*current)->material, merged), splices);
		std::ranges::sort(splices, std::ranges::greater{}, &Splice::at);
		std::string text(a_text);
		for (const auto& splice : splices)
			text.replace(splice.at, splice.length, splice.text);

		// The caller overwrites an author's file, so the text must read back.
		const auto written = DecodeJsonMaterial(text, {});
		if (!written || !*written || (*written)->material != merged)
			return std::unexpected("The edited text does not read back as the same material.");
		return text;
	}
}
