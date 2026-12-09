#pragma once

#include "Format/PbrSchema.h"

#include <array>
#include <cstdint>
#include <string>

namespace cs::features::true_pbr
{
	using PbrParameters = std::array<float, kParameterCount>;

	constexpr PbrParameters DefaultParameters()
	{
		PbrParameters values{};
		std::size_t index = 0;
		for (const auto& parameter : kParameters)
			for (std::uint8_t component = 0; component < parameter.count; ++component)
				values[index++] = parameter.defaultValue;
		return values;
	}

	struct PbrMaterial
	{
		std::uint32_t tileFlags = 0;
		std::array<float, 2> uvOffset{};
		std::array<float, 2> uvScale{};
		float alpha = 1.0f;
		std::uint8_t alphaBlend = 0;
		std::uint32_t blendSource = 0;
		std::uint32_t blendDestination = 0;
		std::uint8_t alphaTestRef = 0;
		bool alphaTest = false;
		bool refraction = false;
		bool refractionFalloff = false;
		float refractionPower = 0.0f;
		bool modelSpaceNormals = false;
		bool emitEnabled = false;
		std::array<float, 3> emittanceColor{};
		float emittanceMult = 1.0f;
		bool externalEmittance = false;
		std::array<std::string, kTextureSlots.size()> textures;
		std::uint32_t payloadVersion = kPayloadVersion;
		std::uint32_t featureFlags = 0;
		PbrParameters parameters = DefaultParameters();
		bool fuzzRoughnessTexture = false;  // fuzz roughness from the displacement green channel

		[[nodiscard]] const std::string& Texture(PbrTexture a_slot) const noexcept
		{
			return textures[static_cast<std::size_t>(a_slot)];
		}

		bool operator==(const PbrMaterial&) const = default;
	};
}
