#include "SkinMaterial.h"

#include "Materials/CanonicalName.h"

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
		constexpr int kVersion = 1;
		constexpr std::string_view kTexturesRoot = "textures\\";
		constexpr std::string_view kTextureExtension = ".dds";

		bool IsDeviceName(std::string_view a_stem)
		{
			constexpr std::array<std::string_view, 4> devices{ "con", "prn", "aux", "nul" };
			return std::ranges::contains(devices, a_stem) ||
			       (a_stem.size() == 4 && (a_stem.starts_with("com") || a_stem.starts_with("lpt")) && a_stem[3] >= '1' && a_stem[3] <= '9');
		}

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
					IsDeviceName(segment.substr(0, segment.find('.'))))
					return false;
				start = end + 1;
			}
			return true;
		}

		std::string ReadTexture(std::string_view a_name, const Json& a_value)
		{
			if (!a_value.is_string())
				throw std::runtime_error(std::format("texture '{}' must be a path", a_name));
			auto path = util::ToLowerAscii(a_value.get_ref<const std::string&>());
			std::ranges::replace(path, '/', '\\');
			if (path.starts_with("data\\"))
				path.erase(0, 5);
			if (!path.empty() && !IsTexturePath(path))
				throw std::runtime_error(std::format("texture '{}' must be a DDS file inside textures/", a_name));
			return path;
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

		Json ParseRoot(std::string_view a_text)
		{
			auto root = Json::parse(a_text, nullptr, true, true);
			if (!root.is_object() || !root.contains("format") || root["format"] != Json(kFormat))
				throw std::runtime_error(std::format("\"format\" must be \"{}\"", kFormat));
			if (!root.contains("version") || root["version"] != Json(kVersion))
				throw std::runtime_error("the version is not supported");
			return root;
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

	std::expected<Material, std::string> ParseMaterial(std::string_view a_text)
	{
		try {
			const auto root = ParseRoot(a_text);
			Material material;
			for (const auto& [name, value] : Member(root, "parameters").items()) {
				const auto found = std::ranges::find(kParameters, name, &Parameter::key);
				if (found == kParameters.end())
					throw std::runtime_error(std::format("unknown parameter '{}'", name));
				material.parameters[static_cast<std::size_t>(found - kParameters.begin())] = ReadParameter(*found, value);
			}
			for (const auto& [name, value] : Member(root, "textures").items()) {
				const auto found = std::ranges::find(kTextureNames, name);
				if (found == kTextureNames.end())
					throw std::runtime_error(std::format("unknown texture '{}'", name));
				material.textures[static_cast<std::size_t>(found - kTextureNames.begin())] = ReadTexture(name, value);
			}
			return material;
		} catch (const std::exception& e) {
			return std::unexpected(e.what());
		}
	}

	std::expected<std::string, std::string> EncodeMaterial(std::string_view a_previous, const Material& a_material)
	{
		try {
			auto root = a_previous.empty() ? Json{ { "format", kFormat }, { "version", kVersion } } : ParseRoot(a_previous);
			auto& parameters = root["parameters"] = Json::object();
			for (std::size_t i = 0; i < kParameters.size(); ++i) {
				if (const auto value = a_material.parameters[i]; value && kParameters[i].toggle)
					parameters[std::string(kParameters[i].key)] = *value != 0.0f;
				else if (value)
					// Four decimals keep hand edits without float noise.
					parameters[std::string(kParameters[i].key)] = std::round(static_cast<double>(*value) * 10000.0) / 10000.0;
			}
			auto& textures = root["textures"] = Json::object();
			for (std::size_t i = 0; i < kTextureCount; ++i) {
				auto path = a_material.textures[i];
				std::ranges::replace(path, '\\', '/');
				if (!path.empty())
					textures[std::string(kTextureNames[i])] = path;
			}
			return root.dump(4) + "\n";
		} catch (const std::exception& e) {
			return std::unexpected(e.what());
		}
	}

	std::optional<std::string> MaterialFileName(std::string_view a_texture)
	{
		auto name = materials::CanonicalName(a_texture, kTexturesRoot);
		if (!name)
			// The engine often names a texture without its root folder.
			name = materials::CanonicalName(std::string(kTexturesRoot).append(a_texture), kTexturesRoot);
		if (!name || !IsTexturePath(*name))
			return std::nullopt;
		return name->substr(0, name->size() - kTextureExtension.size()) + ".csskin.json";
	}
}
