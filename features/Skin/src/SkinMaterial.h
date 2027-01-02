#pragma once

#include "SkinSettings.h"

#include <array>
#include <cstddef>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>

namespace cs::features::skin
{
	// A setting that a material file can override, under upstream's name.
	struct Parameter
	{
		std::string_view key;
		std::string_view label;
		std::string_view help;
		settings::Range<float> range{ 0.0f, 1.0f };
		float Settings::* number = nullptr;
		bool Settings::* toggle = nullptr;

		[[nodiscard]] constexpr float Get(const Settings& a_settings) const { return toggle ? (a_settings.*toggle ? 1.0f : 0.0f) : a_settings.*number; }
		constexpr void Set(Settings& a_settings, float a_value) const
		{
			if (toggle)
				a_settings.*toggle = a_value != 0.0f;
			else
				a_settings.*number = a_value;
		}
	};

	template <class T>
	constexpr Parameter DescribeParameter(T Settings::* a_member)
	{
		const auto& field = kSchema.Find(a_member);
		Parameter parameter{ .key = field.key, .label = field.description, .help = field.help };
		if constexpr (std::same_as<T, bool>) {
			parameter.toggle = a_member;
		} else {
			parameter.range = field.accepted;
			parameter.number = a_member;
		}
		return parameter;
	}

	// Upstream's file order.
	inline constexpr std::array kParameters{
		DescribeParameter(&Settings::Roughness),
		DescribeParameter(&Settings::SecondaryRoughness),
		DescribeParameter(&Settings::SpecularTextureMultiplier),
		DescribeParameter(&Settings::SecondarySpecularStrength),
		DescribeParameter(&Settings::Reflectance),
		DescribeParameter(&Settings::BaseColorMultiplier),
		DescribeParameter(&Settings::PhysicalMainRoughnessMultiplier),
		DescribeParameter(&Settings::PhysicalSecondRoughnessMultiplier),
		DescribeParameter(&Settings::PhysicalSpecularStrength),
		DescribeParameter(&Settings::ExtraEdgeRoughness),
		DescribeParameter(&Settings::Fuzz),
		DescribeParameter(&Settings::FuzzRoughness),
		DescribeParameter(&Settings::FuzzF0),
		DescribeParameter(&Settings::TransmissionEnabled),
		DescribeParameter(&Settings::Transmission),
		DescribeParameter(&Settings::TransmissionDepth),
		DescribeParameter(&Settings::SSSAmount),
		DescribeParameter(&Settings::DetailEnabled),
		DescribeParameter(&Settings::DetailStrength),
		DescribeParameter(&Settings::DetailTiling),
		DescribeParameter(&Settings::BodyTilingMultiplier),
		DescribeParameter(&Settings::WetResponse)
	};

	// Texture i binds at PrepassLaneTexture::FirstSlot + i.
	enum class MaterialTexture : std::size_t
	{
		kControls,
		kWet,
		kDetail,
		kThickness,
		kCount
	};
	inline constexpr auto kTextureCount = static_cast<std::size_t>(MaterialTexture::kCount);
	inline constexpr std::array<std::string_view, kTextureCount> kTextureNames{ "controls", "wet", "detail", "thickness" };

	// Unset values keep those of the layer below; an empty path is no texture.
	struct Material
	{
		std::array<std::optional<float>, kParameters.size()> parameters;
		std::array<std::optional<std::string>, kTextureCount> textures;

		bool operator==(const Material&) const = default;
		[[nodiscard]] bool Empty() const { return *this == Material{}; }
		[[nodiscard]] Settings Over(Settings a_common) const;
		// The values of a_upper over these.
		[[nodiscard]] Material With(const Material& a_upper) const;
	};

	inline constexpr std::string_view kPlayerTarget = "player";

	// One character's layers over the material files of the skin it shows.
	struct Character
	{
		std::string target;                         // "player" or a form key
		std::string name;                           // a note for people
		Material all;                               // parameters only, since a texture fits one UV layout
		std::map<std::string, Material> materials;  // by MaterialFileName

		bool operator==(const Character&) const = default;
	};

	// Upstream's format; any fault rejects the whole file with its reason.
	[[nodiscard]] std::expected<Material, std::string> ParseMaterial(std::string_view a_text);
	// Upstream's character format, under the same rule.
	[[nodiscard]] std::expected<Character, std::string> ParseCharacter(std::string_view a_text);
	// Keeps the other members of a_previous, an earlier text of the file or empty.
	[[nodiscard]] std::expected<std::string, std::string> EncodeMaterial(std::string_view a_previous, const Material& a_material);
	[[nodiscard]] std::expected<std::string, std::string> EncodeCharacter(std::string_view a_previous, const Character& a_character);

	// The lowercase path of a DDS file under Data; an empty path stays empty.
	[[nodiscard]] std::expected<std::string, std::string> TexturePath(std::string_view a_text);
	// The file beside a skin texture; nullopt for a name that is no DDS file.
	[[nodiscard]] std::optional<std::string> MaterialFileName(std::string_view a_texture);
	// The skin texture of a MaterialFileName.
	[[nodiscard]] std::string TextureOf(std::string_view a_fileName);
}
