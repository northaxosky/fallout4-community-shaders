#include "SkinMaterial.h"

#include "Materials/CanonicalName.h"
#include "Utils/PathUtf8.h"
#include "World/FormKey.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace cs::features::skin
{
	namespace
	{
		using Json = nlohmann::ordered_json;

		constexpr std::string_view kFormat = "CommunityShaders.SkinMaterial";
		constexpr std::string_view kCharacterFormat = "CommunityShaders.SkinCharacter";
		constexpr int kVersion = 1;
		constexpr std::size_t kMaxCharacterMaterials = 256;
		constexpr std::string_view kTexturesRoot = "textures\\";
		constexpr std::string_view kTextureExtension = ".dds";
		constexpr std::string_view kMaterialExtension = ".csskin.json";

		// a_path is lowercase with backslashes.
		bool IsTexturePath(std::string_view a_path)
		{
			if (!a_path.starts_with(kTexturesRoot) || !a_path.ends_with(kTextureExtension) || a_path.size() > 1024 ||
				std::ranges::any_of(a_path, [](unsigned char a_char) { return a_char < 32; }))
				return false;
			for (std::size_t start = 0; start <= a_path.size();) {
				const auto end = std::min(a_path.find('\\', start), a_path.size());
				const auto segment = a_path.substr(start, end - start);
				if (segment.empty() || segment.back() == '.' || segment.back() == ' ' || segment.find_first_of(":<>\"|?*") != segment.npos ||
					util::IsWindowsReservedName(segment.substr(0, segment.find('.'))))
					return false;
				start = end + 1;
			}
			return true;
		}

		std::string ReadTexture(std::string_view a_name, const Json& a_value)
		{
			if (!a_value.is_string())
				throw std::runtime_error(std::format("texture '{}' must be a path", a_name));
			auto path = TexturePath(a_value.get_ref<const std::string&>());
			if (!path)
				throw std::runtime_error(std::format("texture '{}': {}", a_name, path.error()));
			return *std::move(path);
		}

		std::string ForwardSlashes(std::string a_path)
		{
			std::ranges::replace(a_path, '\\', '/');
			return a_path;
		}

		void WriteMaterial(Json& a_root, const Material& a_material)
		{
			auto& parameters = a_root["parameters"] = Json::object();
			for (std::size_t i = 0; i < kParameters.size(); ++i) {
				if (const auto value = a_material.parameters[i]; value && kParameters[i].toggle)
					parameters[std::string(kParameters[i].key)] = *value != 0.0f;
				else if (value)
					// Four decimals keep hand edits without float noise.
					parameters[std::string(kParameters[i].key)] = std::round(static_cast<double>(*value) * 10000.0) / 10000.0;
			}
			auto textures = Json::object();
			for (std::size_t i = 0; i < kTextureCount; ++i) {
				if (const auto& path = a_material.textures[i])
					textures[std::string(kTextureNames[i])] = ForwardSlashes(*path);
			}
			if (textures.empty())
				a_root.erase("textures");
			else
				a_root["textures"] = std::move(textures);
		}

		float ReadParameter(const Parameter& a_parameter, const Json& a_value)
		{
			// Upstream writes booleans and accepts 0 and 1 from hand-written files.
			const auto number = a_value.is_boolean() && a_parameter.toggle ? (a_value.get<bool>() ? 1.0f : 0.0f) :
			                    a_value.is_number()                        ? static_cast<float>(a_value.get<double>()) :
			                                                                 std::numeric_limits<float>::quiet_NaN();
			// A NaN fails every comparison.
			if (!(number >= a_parameter.range.min && number <= a_parameter.range.max) || (a_parameter.toggle && number != 0.0f && number != 1.0f))
				throw std::runtime_error(a_parameter.toggle ? std::format("{} must be true or false", a_parameter.key) :
															  std::format("{} must be a number from {} to {}", a_parameter.key, a_parameter.range.min, a_parameter.range.max));
			return number;
		}

		// A missing member is an empty object.
		const Json& Member(const Json& a_root, const char* a_name)
		{
			static const Json none = Json::object();
			const auto found = a_root.find(a_name);
			if (found == a_root.end())
				return none;
			if (!found->is_object())
				throw std::runtime_error(std::format("'{}' must be an object", a_name));
			return *found;
		}

		Json ParseRoot(std::string_view a_text, std::string_view a_format = kFormat)
		{
			auto root = Json::parse(a_text, nullptr, true, true);
			if (!root.is_object() || !root.contains("format") || root["format"] != Json(a_format))
				throw std::runtime_error(std::format("\"format\" must be \"{}\"", a_format));
			if (!root.contains("version") || root["version"] != Json(kVersion))
				throw std::runtime_error("the version is not supported");
			return root;
		}

		Material ReadMaterial(const Json& a_root)
		{
			Material material;
			for (const auto& [name, value] : Member(a_root, "parameters").items()) {
				const auto found = std::ranges::find(kParameters, name, &Parameter::key);
				if (found == kParameters.end())
					throw std::runtime_error(std::format("unknown parameter '{}'", name));
				material.parameters[static_cast<std::size_t>(found - kParameters.begin())] = ReadParameter(*found, value);
			}
			for (const auto& [name, value] : Member(a_root, "textures").items()) {
				const auto found = std::ranges::find(kTextureNames, name);
				if (found == kTextureNames.end())
					throw std::runtime_error(std::format("unknown texture '{}'", name));
				material.textures[static_cast<std::size_t>(found - kTextureNames.begin())] = ReadTexture(name, value);
			}
			return material;
		}

		// "player" or "0xID~Plugin.esm"; upstream drops a load order prefix.
		std::string ReadTarget(const Json& a_root)
		{
			const auto found = a_root.find("target");
			auto text = found != a_root.end() && found->is_string() ? util::ToLowerAscii(found->get_ref<const std::string&>()) : std::string{};
			text.erase(0, text.find_first_not_of(" \t"));
			text.erase(text.find_last_not_of(" \t") + 1);
			if (text == kPlayerTarget)
				return text;
			if (text.starts_with("0x"))
				text.erase(0, 2);
			if (text.find('~') == 8)
				text.erase(0, 2);
			auto key = engine::NormalizeFormKey(text);
			if (key.empty())
				throw std::runtime_error("\"target\" must be \"player\" or an NPC record such as \"0x2F1E~Fallout4.esm\"");
			return key;
		}
	}

	Settings Material::Over(Settings a_common) const
	{
		for (std::size_t i = 0; i < kParameters.size(); ++i) {
			if (parameters[i])
				kParameters[i].Set(a_common, *parameters[i]);
		}
		return a_common;
	}

	Material Material::With(const Material& a_upper) const
	{
		auto result = *this;
		const auto apply = [](auto& a_values, const auto& a_changes) {
			for (std::size_t i = 0; i < a_values.size(); ++i) {
				if (a_changes[i])
					a_values[i] = a_changes[i];
			}
		};
		apply(result.parameters, a_upper.parameters);
		apply(result.textures, a_upper.textures);
		return result;
	}

	std::expected<Material, std::string> ParseMaterial(std::string_view a_text)
	{
		try {
			const auto root = ParseRoot(a_text);
			auto material = ReadMaterial(root);
			// Below a file there is no texture to take away.
			for (auto& texture : material.textures) {
				if (texture && texture->empty())
					texture.reset();
			}
			return material;
		} catch (const std::exception& e) {
			return std::unexpected(e.what());
		}
	}

	std::expected<Character, std::string> ParseCharacter(std::string_view a_text)
	{
		try {
			const auto root = ParseRoot(a_text, kCharacterFormat);
			Character character{ .target = ReadTarget(root), .all = ReadMaterial(Member(root, "all")) };
			if (const auto name = root.find("name"); name != root.end() && name->is_string())
				character.name = name->get<std::string>();
			if (std::ranges::any_of(character.all.textures, [](const auto& a_texture) { return a_texture.has_value(); }))
				throw std::runtime_error("\"all\" cannot hold textures; put them under \"materials\"");
			const auto& materials = Member(root, "materials");
			if (materials.size() > kMaxCharacterMaterials)
				throw std::runtime_error(std::format("\"materials\" holds more than {} skin textures", kMaxCharacterMaterials));
			for (const auto& [texture, value] : materials.items()) {
				const auto name = MaterialFileName(texture);
				if (!name || !value.is_object())
					throw std::runtime_error(std::format("'{}' must be a skin texture path with an object", texture));
				if (auto material = ReadMaterial(value); !material.Empty())
					character.materials.insert_or_assign(*name, std::move(material));
			}
			return character;
		} catch (const std::exception& e) {
			return std::unexpected(e.what());
		}
	}

	std::expected<std::string, std::string> EncodeMaterial(std::string_view a_previous, const Material& a_material)
	{
		try {
			auto root = a_previous.empty() ? Json{ { "format", kFormat }, { "version", kVersion } } : ParseRoot(a_previous);
			WriteMaterial(root, a_material);
			return root.dump(4) + "\n";
		} catch (const std::exception& e) {
			return std::unexpected(e.what());
		}
	}

	std::expected<std::string, std::string> EncodeCharacter(std::string_view a_previous, const Character& a_character)
	{
		try {
			auto root = a_previous.empty() ? Json{ { "format", kCharacterFormat }, { "version", kVersion } } : ParseRoot(a_previous, kCharacterFormat);
			root["target"] = a_character.target;
			root["name"] = a_character.name;
			WriteMaterial(root["all"] = Json::object(), a_character.all);
			auto& materials = root["materials"] = Json::object();
			for (const auto& [name, material] : a_character.materials)
				WriteMaterial(materials[ForwardSlashes(TextureOf(name))] = Json::object(), material);
			return root.dump(4) + "\n";
		} catch (const std::exception& e) {
			return std::unexpected(e.what());
		}
	}

	std::expected<std::string, std::string> TexturePath(std::string_view a_text)
	{
		auto path = util::ToLowerAscii(a_text);
		std::ranges::replace(path, '/', '\\');
		if (path.starts_with("data\\"))
			path.erase(0, 5);
		if (!path.empty() && !IsTexturePath(path))
			return std::unexpected("the path must be a DDS file inside textures/");
		return path;
	}

	std::string TextureOf(std::string_view a_fileName)
	{
		return std::string(a_fileName.substr(0, a_fileName.size() - kMaterialExtension.size())).append(kTextureExtension);
	}

	std::optional<std::string> MaterialFileName(std::string_view a_texture)
	{
		auto name = materials::CanonicalName(a_texture, kTexturesRoot);
		if (!name)
			// The engine often names a texture without its root folder.
			name = materials::CanonicalName(std::string(kTexturesRoot).append(a_texture), kTexturesRoot);
		if (!name || !IsTexturePath(*name))
			return std::nullopt;
		return name->substr(0, name->size() - kTextureExtension.size()).append(kMaterialExtension);
	}
}
