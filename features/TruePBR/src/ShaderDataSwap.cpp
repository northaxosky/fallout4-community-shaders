#include "ShaderDataSwap.h"

#include "RE/B/BSShaderData.h"
#include "RE/B/BSShaderProperty.h"
#include "RE/B/BSShaderTextureSet.h"

#include <array>

namespace cs::features::true_pbr
{
	namespace
	{
		using Slot = RE::BSShaderProperty::TextureTypeEnum;

		// Indexed by PbrTexture; envmap and index 9 are never written.
		constexpr std::array<Slot, 8> kEngineSlots{
			Slot::kBase, Slot::kNormal, Slot::kGlow, Slot::kDisplacement,
			Slot::kSmoothSpec, Slot::kMultilayer, Slot::kWrinkles,
			Slot::kGreyscale
		};
		static_assert(kEngineSlots.size() == kTextureSlots.size());
	}

	void WriteTextureNames(RE::BSShaderTextureSet& a_set, const PbrMaterial& a_material)
	{
		// Clearing every slot first empties envmap (4) and the unused 9.
		auto& names = a_set.textureNames;
		for (auto& name : names)
			name = "";
		for (std::size_t slot = 0; slot < kTextureSlots.size(); ++slot)
			names[static_cast<std::size_t>(kEngineSlots[slot])] = a_material.textures[slot].c_str();
	}

	void ShaderDataSwap(RE::BSShaderData& a_data, const MaterialRecord& a_record)
	{
		const auto& m = a_record.material;

		a_data.clampMode = static_cast<RE::BSGraphics::TextureAddressMode>(m.tileFlags);
		a_data.uvOffset = { m.uvOffset[0], m.uvOffset[1] };
		a_data.uvScale = { m.uvScale[0], m.uvScale[1] };

		a_data.alpha = m.alpha;
		a_data.alphaBlend = m.alphaBlend != 0;
		a_data.alphaSrcBlendMode = static_cast<RE::NiAlphaProperty::AlphaFunction>(m.blendSource);
		a_data.alphaDestBlendMode = static_cast<RE::NiAlphaProperty::AlphaFunction>(m.blendDestination);
		a_data.alphaTestRef = static_cast<std::int8_t>(m.alphaTestRef);
		a_data.alphaTest = m.alphaTest;

		a_data.refraction = m.refraction;
		a_data.refractionFalloff = m.refractionFalloff;
		a_data.refractionPower = m.refractionPower;
		a_data.modelSpaceNormals = m.modelSpaceNormals;
		a_data.externalEmittance = m.externalEmittance;

		a_data.emitEnabled = m.emitEnabled;
		a_data.emittanceMult = m.emittanceMult;
		// The engine never tests emitEnabled; vanilla files encode off as black.
		a_data.emittanceColor = m.emitEnabled ? RE::NiColor{ m.emittanceColor[0], m.emittanceColor[1], m.emittanceColor[2] } : RE::NiColor{ 0.0f, 0.0f, 0.0f };

		WriteTextureNames(*a_data.textureSet, m);

		// Glow is bound only for the glowmap class, so it follows the emissive texture.
		a_data.glowmap = !m.Texture(PbrTexture::kEmissive).empty();

		a_data.specularEnabled = false;
		a_data.environmentMapping = false;
		a_data.rimLighting = false;
		a_data.backLighting = false;
		a_data.subSurfaceLighting = false;
		// The engine picks the row: lookupScale, or a color swap's index.
		a_data.grayscaleToPaletteColor = !m.Texture(PbrTexture::kPalette).empty();
		// PBR hair draws as an ordinary surface, as upstream.
		a_data.hair = false;

		a_data.materialPath = a_record.name.c_str();
	}

	PbrMaterial VanillaValues(const RE::BSShaderData& a_data)
	{
		PbrMaterial m;
		m.tileFlags = static_cast<std::uint32_t>(a_data.clampMode.get());
		m.uvOffset = { a_data.uvOffset.x, a_data.uvOffset.y };
		m.uvScale = { a_data.uvScale.x, a_data.uvScale.y };

		m.alpha = a_data.alpha;
		m.alphaBlend = a_data.alphaBlend ? 1 : 0;
		m.blendSource = static_cast<std::uint32_t>(a_data.alphaSrcBlendMode.get());
		m.blendDestination = static_cast<std::uint32_t>(a_data.alphaDestBlendMode.get());
		m.alphaTestRef = static_cast<std::uint8_t>(a_data.alphaTestRef);
		m.alphaTest = a_data.alphaTest;

		m.refraction = a_data.refraction;
		m.refractionFalloff = a_data.refractionFalloff;
		m.refractionPower = a_data.refractionPower;
		m.modelSpaceNormals = a_data.modelSpaceNormals;
		m.tree = a_data.tree;
		m.externalEmittance = a_data.externalEmittance;

		m.emitEnabled = a_data.emitEnabled;
		m.emittanceMult = a_data.emittanceMult;
		m.emittanceColor = { a_data.emittanceColor.r, a_data.emittanceColor.g, a_data.emittanceColor.b };

		if (a_data.textureSet) {
			const auto& names = a_data.textureSet->textureNames;
			const auto name = [&](Slot a_slot) { return std::string(names[static_cast<std::size_t>(a_slot)].c_str()); };
			m.textures[static_cast<std::size_t>(PbrTexture::kBaseColor)] = name(Slot::kBase);
			m.textures[static_cast<std::size_t>(PbrTexture::kNormal)] = name(Slot::kNormal);
			// Hair keeps its flow map in the glow slot.
			if (a_data.glowmap && !a_data.hair)
				m.textures[static_cast<std::size_t>(PbrTexture::kEmissive)] = name(Slot::kGlow);
			if (a_data.grayscaleToPaletteColor)
				m.textures[static_cast<std::size_t>(PbrTexture::kPalette)] = name(Slot::kGreyscale);
		}
		return m;
	}
}
