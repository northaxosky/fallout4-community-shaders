#include "LightAuthoring.h"

#include "Settings/FeatureConfig.h"
#include "Utils/AtomicFile.h"
#include "Utils/DirectoryScan.h"
#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"

#include <algorithm>
#include <format>
#include <limits>
#include <string_view>
#include <tuple>

namespace cs::features::light_limit_fix
{
	namespace
	{
		using feature_config::ScalarReadStatus;
		using settings::Float3;

		template <class T>
		struct Field
		{
			std::string_view key;
			std::optional<T> AuthoredLight::* member;
			float minimum = std::numeric_limits<float>::lowest();
			bool placedOnly = false;
		};

		// FO4: occupied LIGH bits and spot fields require external per-form authoring.
		constexpr std::tuple kFields{
			Field<bool>{ "inverse_square", &AuthoredLight::inverseSquare },
			Field<bool>{ "linear", &AuthoredLight::linear },
			Field<float>{ "cutoff", &AuthoredLight::cutoff },
			Field<float>{ "size", &AuthoredLight::size },
			Field<util::Rgb>{ "color", &AuthoredLight::color },
			Field<float>{ "fade", &AuthoredLight::fade, 0.0f },
			Field<float>{ "radius", &AuthoredLight::radius, 0.1f },
			Field<Float3>{ "offset", &AuthoredLight::offset, std::numeric_limits<float>::lowest(), true },
			Field<std::uint32_t>{ "flags", &AuthoredLight::flags },
			Field<float>{ "shadow_depth_bias", &AuthoredLight::shadowDepthBias, 0.0f }
		};

		template <class Visitor>
		void ForEachField(Visitor&& a_visit)
		{
			std::apply([&](const auto&... a_field) { (a_visit(a_field), ...); }, kFields);
		}

		std::optional<bool> ReadValue(const toml::node& a_node, const Field<bool>&)
		{
			return a_node.is_boolean() ? a_node.value_exact<bool>() : std::nullopt;
		}

		std::optional<float> ReadValue(const toml::node& a_node, const Field<float>& a_field)
		{
			float value = 0;
			return feature_config::ReadFloat(a_node, value, a_field.minimum) == ScalarReadStatus::kValid ? std::optional{ value } : std::nullopt;
		}

		std::optional<util::Rgb> ReadValue(const toml::node& a_node, const Field<util::Rgb>&)
		{
			const auto text = a_node.value_exact<std::string_view>();
			return text ? util::ParseHexColor(*text) : std::nullopt;
		}

		std::optional<Float3> ReadValue(const toml::node& a_node, const Field<Float3>& a_field)
		{
			const auto* array = a_node.as_array();
			Float3 value{};
			if (!array || array->size() != value.size())
				return std::nullopt;
			for (std::size_t i = 0; i < value.size(); ++i) {
				if (feature_config::ReadFloat(*array->get(i), value[i], a_field.minimum) != ScalarReadStatus::kValid)
					return std::nullopt;
			}
			return value;
		}

		std::optional<std::uint32_t> ReadValue(const toml::node& a_node, const Field<std::uint32_t>&)
		{
			const auto* array = a_node.as_array();
			if (!array)
				return std::nullopt;
			std::uint32_t flags = 0;
			for (const auto& name : *array) {
				const auto found = std::ranges::find(kAuthoredFlags, name.value_exact<std::string_view>(),
					[](const LightFlag& a_flag) { return std::optional{ a_flag.name }; });
				if (found == kAuthoredFlags.end())
					return std::nullopt;
				flags |= found->bit;
			}
			return flags;
		}

		settings::Value ToSetting(std::uint32_t a_flags)
		{
			settings::StringList names;
			for (const auto& [name, bit] : kAuthoredFlags) {
				if (a_flags & bit)
					names.emplace_back(name);
			}
			return names;
		}
		settings::Value ToSetting(const util::Rgb& a_value) { return util::FormatHexColor(a_value); }
		template <class T>
		settings::Value ToSetting(const T& a_value)
		{
			return a_value;
		}

		bool ReadLight(const toml::table& a_entry, LightDefinition& a_definition, std::string& a_error)
		{
			for (const auto& [key, node] : a_entry) {
				if (key == "plugin" || key == "form_id")
					continue;
				bool known = false, valid = false;
				ForEachField([&](const auto& a_field) {
					if (key != a_field.key || (a_field.placedOnly && !a_definition.reference))
						return;
					known = true;
					auto& value = a_definition.data.*a_field.member;
					value = ReadValue(node, a_field);
					valid = value.has_value();
				});
				if (!valid) {
					a_error = std::format("{} light field: {}", known ? "Invalid" : "Unknown", key.str());
					return false;
				}
			}
			return true;
		}

		std::string RenderLightDefinitions(std::span<const LightDefinition> a_definitions)
		{
			std::string text = "# Written by the CS Editor. Rename this file to ship it.\n";
			for (const auto& [identity, reference, data] : a_definitions) {
				text += std::format("\n[[{}]]\nplugin = {}\nform_id = 0x{:X}\n", reference ? "references" : "lights",
					settings::FormatValue(identity.plugin), identity.formID);
				ForEachField([&](const auto& a_field) {
					if (const auto& value = data.*a_field.member)
						text += std::format("{} = {}\n", a_field.key, settings::FormatValue(ToSetting(*value)));
				});
			}
			return text;
		}

		bool IsEditorFile(const std::filesystem::path& a_path)
		{
			return util::EqualsIgnoreCase(util::PathToUtf8(a_path.filename()), util::PathToUtf8(kEditorFile));
		}
	}

	void AuthoredLight::Apply(const AuthoredLight& a_override)
	{
		ForEachField([&](const auto& a_field) {
			if (const auto& value = a_override.*a_field.member)
				this->*a_field.member = value;
		});
	}

	bool ParseLightDefinitions(const toml::table& a_table,
		std::vector<LightDefinition>& a_definitions, std::string& a_error)
	{
		using namespace feature_config;
		std::vector<LightDefinition> candidate;
		for (const auto& [key, node] : a_table) {
			const bool reference = key.str() == "references";
			if (!reference && key.str() != "lights") {
				a_error = "Unknown light document key: " + std::string(key.str());
				return false;
			}
			const auto* array = node.as_array();
			if (!array) {
				a_error = "Expected [[lights]] or [[references]]";
				return false;
			}
			for (const auto& element : *array) {
				const auto* entry = element.as_table();
				LightDefinition definition;
				definition.reference = reference;
				std::uint64_t id = 0;
				if (!entry ||
					ReadString(*entry, "plugin", definition.identity.plugin) != ScalarReadStatus::kValid ||
					definition.identity.plugin.empty() ||
					ReadUnsignedInteger(*entry, "form_id", id, 1, 0xFFFFFF) != ScalarReadStatus::kValid) {
					a_error = "Each light requires plugin and a nonzero plugin-local form_id";
					return false;
				}
				definition.identity.formID = static_cast<std::uint32_t>(id);
				if (!ReadLight(*entry, definition, a_error))
					return false;
				candidate.push_back(std::move(definition));
			}
		}
		a_definitions = std::move(candidate);
		return true;
	}

	bool LoadLightDefinitions(const std::filesystem::path& a_directory,
		LightDocuments& a_documents, std::string& a_error)
	{
		std::error_code ec;
		const bool exists = std::filesystem::exists(a_directory, ec);
		if (ec) {
			a_error = ec.message();
			return false;
		}
		if (!exists) {
			a_documents = {};
			return true;
		}
		std::vector<std::filesystem::path> files;
		util::ForEachDirectoryEntry(a_directory, ec, [&](const std::filesystem::directory_entry& a_file) {
			if (a_file.path().extension() == ".toml")
				files.push_back(a_file.path());
		});
		if (ec) {
			a_error = ec.message();
			return false;
		}
		std::ranges::sort(files);
		LightDocuments candidate;
		const auto load = [&](const std::filesystem::path& a_path, std::vector<LightDefinition>& a_definitions) {
			const auto document = feature_config::LoadFile(a_path);
			std::vector<LightDefinition> entries;
			std::string error;
			if (document.status != feature_config::FileLoadStatus::kParsed ||
				!ParseLightDefinitions(document.table, entries, error)) {
				candidate.rejected.push_back(util::PathToUtf8(a_path) + ": " +
											 (document.error.empty() ? error : document.error));
				return false;
			}
			a_definitions.insert(a_definitions.end(), entries.begin(), entries.end());
			return true;
		};
		for (const auto& path : files) {
			if (!IsEditorFile(path))
				load(path, candidate.definitions);
			else if (!load(path, candidate.editor))
				candidate.editorError = candidate.rejected.back();
		}
		a_documents = std::move(candidate);
		return true;
	}

	bool SaveEditorLights(const std::filesystem::path& a_directory,
		std::span<const LightDefinition> a_definitions, std::string& a_error)
	{
		std::error_code ec;
		std::filesystem::create_directories(a_directory, ec);
		const auto path = a_directory / kEditorFile;
		if (ec || !util::WriteFileAtomically(path, RenderLightDefinitions(a_definitions))) {
			a_error = "Could not write " + util::PathToUtf8(path);
			return false;
		}
		return true;
	}
}
