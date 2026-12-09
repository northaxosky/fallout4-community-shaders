#include "Format/PbrJson.h"

#include "Utils/StringCompare.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <string>
#include <tuple>
#include <type_traits>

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

		// Out-of-range values become infinite so validation names them.
		float ToFloat(double a_value)
		{
			constexpr auto max = static_cast<double>(std::numeric_limits<float>::max());
			if (a_value > max)
				return std::numeric_limits<float>::infinity();
			if (a_value < -max)
				return -std::numeric_limits<float>::infinity();
			return static_cast<float>(a_value);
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

		// The game splits paths on either separator; one canonical form keeps records comparable.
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
				for (const auto& [key, value] : Object(a_object, a_path).items()) {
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
				auto* first = _decoded.material.parameters.data();
				for (const auto& parameter : kParameters) {
					if (&parameter == &a_parameter)
						break;
					first += parameter.count;
				}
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
	}

	std::optional<DecodeResult> DecodeJsonMaterial(std::string_view a_text, const PbrMaterial& a_vanilla) noexcept
	{
		// The engine parses up to the last '}'.
		const auto last = a_text.rfind('}');
		const auto text = last == std::string_view::npos ? a_text : a_text.substr(0, last + 1);
		try {
			const auto root = Json::parse(text.begin(), text.end(), nullptr, true, true);
			if (!root.is_object())
				return std::nullopt;
			for (const auto& [key, value] : root.items()) {
				if (!util::EqualsIgnoreCase(key, kRoot))
					continue;
				DecodedMaterial decoded{ a_vanilla, {} };
				Reader(decoded).TruePbr(value);
				return decoded;
			}
			return std::nullopt;
		} catch (const Json::parse_error& e) {
			return std::unexpected(SyntaxError(text, e.byte));
		} catch (const ShapeError& e) {
			return std::unexpected(e.message);
		} catch (const std::exception& e) {
			return std::unexpected(std::format("The TruePBR object cannot be read: {}", e.what()));
		}
	}
}
