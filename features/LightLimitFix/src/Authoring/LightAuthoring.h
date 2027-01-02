#pragma once

#include "Utils/HexColor.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

namespace cs::features::light_limit_fix
{
	// The CS Editor writes this file alone; it loads last, so it wins.
	inline constexpr auto kEditorFile = L"CSEditor.toml";

	struct FormIdentity
	{
		std::string plugin;
		std::uint32_t formID = 0;

		bool operator==(const FormIdentity&) const = default;
	};

	struct LightFlag
	{
		std::string_view name;
		std::uint32_t bit;
	};
	// FO4: OBJ_LIGH bits an entry may replace.
	inline constexpr std::array kAuthoredFlags{
		LightFlag{ "negative", 1 << 2 },
		LightFlag{ "flicker", 1 << 3 },
		LightFlag{ "pulse", 1 << 7 },
		LightFlag{ "pulse_slow", 1 << 8 }
	};
	inline constexpr std::uint32_t kNegativeFlag = kAuthoredFlags[0].bit;
	// The only flags whose lights LIGH::Update dims and moves.
	inline constexpr std::uint32_t kAnimatedFlags = kAuthoredFlags[1].bit | kAuthoredFlags[2].bit | kAuthoredFlags[3].bit;

	struct AuthoredLight
	{
		std::optional<bool> inverseSquare;
		std::optional<bool> linear;
		std::optional<float> cutoff;
		std::optional<float> size;
		std::optional<util::Rgb> color;
		std::optional<float> fade;
		std::optional<float> radius;
		// Placed lights only, in the light's own axes.
		std::optional<std::array<float, 3>> offset;
		// Replaces all of kAuthoredFlags; 0 clears them.
		std::optional<std::uint32_t> flags;
		std::optional<float> shadowDepthBias;

		void Apply(const AuthoredLight& a_override);
		// True when the entry replaces the falloff, which stops the derivation.
		bool SetsFalloff() const noexcept { return inverseSquare || linear || cutoff || size; }
		bool operator==(const AuthoredLight&) const = default;
	};

	struct LightDefinition
	{
		FormIdentity identity;
		bool reference = false;
		AuthoredLight data;

		bool operator==(const LightDefinition&) const = default;
	};

	struct LightDocuments
	{
		std::vector<LightDefinition> definitions;
		std::vector<LightDefinition> editor;
		// Set when the editor's file could not be read; saving would destroy it.
		std::string editorError;
		// One "<path>: <reason>" per document rejected as a whole.
		std::vector<std::string> rejected;
	};

	bool ParseLightDefinitions(const toml::table& a_table,
		std::vector<LightDefinition>& a_definitions, std::string& a_error);
	// Fails only when the directory cannot be read.
	bool LoadLightDefinitions(const std::filesystem::path& a_directory,
		LightDocuments& a_documents, std::string& a_error);
	bool SaveEditorLights(const std::filesystem::path& a_directory,
		std::span<const LightDefinition> a_definitions, std::string& a_error);
}
