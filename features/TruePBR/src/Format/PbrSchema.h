#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

// Mirrors Material Editor's TruePbrSchema.cs; keys are upstream's names.
namespace cs::features::true_pbr
{
	inline constexpr std::uint32_t kVersion = 2;
	inline constexpr std::string_view kGlintGroup = "glintParameters";
	inline constexpr std::string_view kFuzzRoughnessTextureKey = "fuzzRoughnessTexture";
	inline constexpr float kUnbounded = std::numeric_limits<float>::infinity();

	struct PbrParameter
	{
		std::string_view name;
		std::string_view label;
		std::uint8_t count;  // components; colors take three
		float defaultValue;
		float min;
		float max;
		std::string_view group = {};  // object under "parameters" holding the key
		float editMax = 3.0f;         // slider end where max is unbounded
	};

	// TruePBR 2.0 order, defaults and ranges.
	inline constexpr std::array kParameters{
		PbrParameter{ "roughnessScale", "Roughness Scale", 1, 1.0f, 0.0f, kUnbounded },
		PbrParameter{ "specularLevel", "Specular Level", 1, 0.04f, 0.0f, 3.0f },
		PbrParameter{ "displacementScale", "Displacement Scale", 1, 1.0f, 0.0f, kUnbounded },
		PbrParameter{ "subsurfaceColor", "Subsurface Color", 3, 0.0f, 0.0f, kUnbounded, {}, 1.0f },
		PbrParameter{ "subsurfaceOpacity", "Subsurface Opacity", 1, 0.0f, 0.0f, 1.0f },
		PbrParameter{ "coatColor", "Coat Color", 3, 1.0f, 0.0f, kUnbounded, {}, 1.0f },
		PbrParameter{ "coatStrength", "Coat Strength", 1, 1.0f, 0.0f, 1.0f },
		PbrParameter{ "coatRoughness", "Coat Roughness", 1, 1.0f, 0.0f, 1.0f },
		PbrParameter{ "coatSpecularLevel", "Coat Specular Level", 1, 0.04f, 0.0f, 1.0f },
		PbrParameter{ "fuzzColor", "Fuzz Color", 3, 0.0f, 0.0f, kUnbounded, {}, 1.0f },
		PbrParameter{ "fuzzWeight", "Fuzz Weight", 1, 0.0f, 0.0f, 1.0f },
		PbrParameter{ "fuzzRoughness", "Fuzz Roughness", 1, -1.0f, -kUnbounded, kUnbounded, {}, 1.0f },  // negative keeps the base roughness
		PbrParameter{ "screenSpaceScale", "Glint Screen Space Scale", 1, 1.5f, 1.0f, kUnbounded, kGlintGroup },
		PbrParameter{ "logMicrofacetDensity", "Glint Log Microfacet Density", 1, 40.0f, 1.0f, 40.0f, kGlintGroup },
		PbrParameter{ "microfacetRoughness", "Glint Microfacet Roughness", 1, 0.015f, 0.005f, 0.3f, kGlintGroup },
		PbrParameter{ "densityRandomization", "Glint Density Randomization", 1, 2.0f, 0.0f, 5.0f, kGlintGroup },
		PbrParameter{ "subsurfaceBalance", "Subsurface Balance", 1, 0.75f, 0.0f, 1.0f },
		PbrParameter{ "thinSurfaceSpecularWeight", "Thin Surface Specular Weight", 1, 0.5f, 0.0f, 1.0f },
		PbrParameter{ "thinSurfaceBackSpecularWeight", "Thin Surface Back Specular Weight", 1, 0.5f, 0.0f, 1.0f },
		PbrParameter{ "thinSurfaceBackRoughnessScale", "Thin Surface Back Roughness Scale", 1, 1.0f, 0.0f, 3.0f }
	};

	consteval std::size_t CountParameterComponents()
	{
		std::size_t total = 0;
		for (const auto& parameter : kParameters)
			total += parameter.count;
		return total;
	}

	inline constexpr std::size_t kParameterCount = CountParameterComponents();
	static_assert(kParameterCount == 26);

	consteval std::size_t ParameterIndex(std::string_view a_name)
	{
		std::size_t index = 0;
		for (const auto& parameter : kParameters) {
			if (parameter.name == a_name)
				return index;
			index += parameter.count;
		}
		throw "unknown parameter";
	}

	// Component index of an entry of kParameters.
	constexpr std::size_t ParameterOffset(const PbrParameter& a_parameter)
	{
		std::size_t index = 0;
		for (const auto* parameter = kParameters.data(); parameter != &a_parameter; ++parameter)
			index += parameter->count;
		return index;
	}

	struct ParameterComponent
	{
		const PbrParameter* parameter;
		std::size_t component;
	};

	constexpr ParameterComponent ParameterAt(std::size_t a_index)
	{
		for (const auto& parameter : kParameters) {
			if (a_index < parameter.count)
				return { &parameter, a_index };
			a_index -= parameter.count;
		}
		return { nullptr, 0 };
	}

	namespace feature
	{
		inline constexpr std::uint32_t kSubsurface = 1u << 0;
		inline constexpr std::uint32_t kTwoLayer = 1u << 1;
		inline constexpr std::uint32_t kColoredCoat = 1u << 2;
		inline constexpr std::uint32_t kInterlayerParallax = 1u << 3;
		inline constexpr std::uint32_t kCoatNormal = 1u << 4;
		inline constexpr std::uint32_t kFuzz = 1u << 5;
		inline constexpr std::uint32_t kHairMarschner = 1u << 6;
		inline constexpr std::uint32_t kGlint = 1u << 7;
		inline constexpr std::uint32_t kFoliage = 1u << 8;
		inline constexpr std::uint32_t kThinSurface = 1u << 9;
	}

	struct PbrFeature
	{
		std::string_view name;
		std::string_view label;
		std::uint32_t mask;
	};

	inline constexpr std::array kFeatures{
		PbrFeature{ "subsurface", "Subsurface", feature::kSubsurface },
		PbrFeature{ "twoLayer", "Two Layer", feature::kTwoLayer },
		PbrFeature{ "coloredCoat", "Colored Coat", feature::kColoredCoat },
		PbrFeature{ "interlayerParallax", "Interlayer Parallax", feature::kInterlayerParallax },
		PbrFeature{ "coatNormal", "Coat Normal", feature::kCoatNormal },
		PbrFeature{ "fuzz", "Fuzz", feature::kFuzz },
		PbrFeature{ "hairMarschner", "Hair Marschner", feature::kHairMarschner },
		PbrFeature{ "glint", "Glint", feature::kGlint },
		PbrFeature{ "foliage", "Foliage", feature::kFoliage },
		PbrFeature{ "thinSurface", "Thin Surface", feature::kThinSurface }
	};

	// The switches that shade when some conflict, as TruePBR.cpp:1253-1331.
	constexpr std::uint32_t ResolveFeatures(std::uint32_t a_flags) noexcept
	{
		constexpr auto coat = feature::kColoredCoat | feature::kInterlayerParallax | feature::kCoatNormal;
		if (a_flags & feature::kTwoLayer)
			return a_flags & (feature::kTwoLayer | coat);
		if (a_flags & feature::kHairMarschner)
			return feature::kHairMarschner;
		return a_flags & ~(coat | (a_flags & feature::kFuzz ? feature::kGlint : 0u));
	}

	enum class PbrTexture : std::uint8_t
	{
		kBaseColor,
		kNormal,
		kEmissive,
		kDisplacement,
		kRmaos,
		kFeatures0,
		kFeatures1,
		kPalette
	};

	struct PbrTextureSlot
	{
		std::string_view name;
		std::string_view label;
		bool required;
		std::uint32_t requiredByFeature;  // feature mask, or 0
		bool pbrOnly;                     // no vanilla map exists, so it lives in pbr
	};

	inline constexpr std::array kTextureSlots{
		PbrTextureSlot{ "baseColor", "Base Color", true, 0, false },
		PbrTextureSlot{ "normal", "Normal", true, 0, false },
		PbrTextureSlot{ "emissive", "Emissive", false, 0, false },
		PbrTextureSlot{ "displacement", "Displacement", false, feature::kInterlayerParallax, true },
		PbrTextureSlot{ "rmaos", "RMAOS", true, 0, true },
		PbrTextureSlot{ "features0", "Features 0", false, 0, true },
		PbrTextureSlot{ "features1", "Features 1", false, feature::kCoatNormal, true },
		PbrTextureSlot{ "palette", "Palette", false, 0, false }
	};
}
