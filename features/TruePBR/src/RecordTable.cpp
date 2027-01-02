#include "RecordTable.h"

#include "Render/PrepassLane.h"

#include <array>

namespace cs::features::true_pbr
{
	namespace
	{
		struct FeatureBit
		{
			std::uint32_t feature;
			std::uint32_t flag;
		};

		constexpr std::array kFeatureBits{
			FeatureBit{ feature::kSubsurface, TruePBRRecord::Subsurface },
			FeatureBit{ feature::kTwoLayer, TruePBRRecord::TwoLayer },
			FeatureBit{ feature::kColoredCoat, TruePBRRecord::ColoredCoat },
			FeatureBit{ feature::kInterlayerParallax, TruePBRRecord::InterlayerParallax },
			FeatureBit{ feature::kCoatNormal, TruePBRRecord::CoatNormal },
			FeatureBit{ feature::kFuzz, TruePBRRecord::Fuzz },
			FeatureBit{ feature::kHairMarschner, TruePBRRecord::HairMarschner },
			FeatureBit{ feature::kGlint, TruePBRRecord::Glint },
			FeatureBit{ feature::kFoliage, TruePBRRecord::Foliage },
			FeatureBit{ feature::kThinSurface, TruePBRRecord::ThinSurface }
		};
		static_assert(kFeatureBits.size() == kFeatures.size());

		std::uint32_t RecordFlags(const PbrMaterial& a_material) noexcept
		{
			auto flags = TruePBRRecord::Valid;
			if (!a_material.Texture(PbrTexture::kEmissive).empty())
				flags |= TruePBRRecord::HasEmissive;
			const auto features = a_material.featureFlags;
			for (const auto& bit : kFeatureBits) {
				if (features & bit.feature)
					flags |= bit.flag;
			}
			if ((features & feature::kFuzz) && a_material.fuzzRoughnessTexture && !a_material.Texture(PbrTexture::kDisplacement).empty())
				flags |= TruePBRRecord::FuzzRoughnessTexture;
			// A coat normal takes the channels of the face normal a tree needs.
			if (a_material.tree && !(features & feature::kTwoLayer))
				flags |= TruePBRRecord::Tree | (features & feature::kSubsurface ? TruePBRRecord::Foliage : 0u);
			return flags;
		}

		// Zero parameters are the full density; the prepass applied the blend's.
		constexpr TruePBRRecord::Row LandscapeGlintRow() noexcept
		{
			return { .flags = TruePBRRecord::Valid | TruePBRRecord::Glint, .thinSurfaceSpecularWeight = 1.0f, .thinSurfaceBackSpecularWeight = DefaultParameters()[ParameterIndex("thinSurfaceBackSpecularWeight")] };
		}

		TruePBRRecord::Row MakeTableRow(RecordId a_id, const PbrMaterial* a_material)
		{
			if (a_id == TruePBRRecord::LandscapeGlintId)
				return LandscapeGlintRow();
			auto row = a_material ? MakeRecordRow(*a_material) : TruePBRRecord::Row{};
			// The light passes cannot find this id; a restart gives a lower one.
			if (a_id > TruePBRRecord::IdMask)
				row.flags &= ~TruePBRRecord::ShadedLobes;
			return row;
		}
	}

	TruePBRRecord::Row MakeRecordRow(const PbrMaterial& a_material) noexcept
	{
		const auto& parameters = a_material.parameters;
		const auto color = [&parameters](std::size_t a_index) {
			return TruePBRRecord::float3{ parameters[a_index], parameters[a_index + 1], parameters[a_index + 2] };
		};
		return {
			.roughnessScale = parameters[ParameterIndex("roughnessScale")],
			.specularLevel = parameters[ParameterIndex("specularLevel")],
			.flags = RecordFlags(a_material),
			.displacementScale = parameters[ParameterIndex("displacementScale")],
			.subsurfaceColor = color(ParameterIndex("subsurfaceColor")),
			.subsurfaceOpacity = parameters[ParameterIndex("subsurfaceOpacity")],
			.coatColor = color(ParameterIndex("coatColor")),
			.coatStrength = parameters[ParameterIndex("coatStrength")],
			.coatRoughness = parameters[ParameterIndex("coatRoughness")],
			.coatSpecularLevel = parameters[ParameterIndex("coatSpecularLevel")],
			.subsurfaceBalance = parameters[ParameterIndex("subsurfaceBalance")],
			.fuzzRoughness = parameters[ParameterIndex("fuzzRoughness")],
			.fuzzColor = color(ParameterIndex("fuzzColor")),
			.fuzzWeight = parameters[ParameterIndex("fuzzWeight")],
			.thinSurfaceSpecularWeight = parameters[ParameterIndex("thinSurfaceSpecularWeight")],
			.thinSurfaceBackSpecularWeight = parameters[ParameterIndex("thinSurfaceBackSpecularWeight")],
			.thinSurfaceBackRoughnessScale = parameters[ParameterIndex("thinSurfaceBackRoughnessScale")],
			.glint = { parameters[ParameterIndex("screenSpaceScale")], 40.0f - parameters[ParameterIndex("logMicrofacetDensity")],
				parameters[ParameterIndex("microfacetRoughness")], parameters[ParameterIndex("densityRandomization")] }
		};
	}

	static_assert(TruePBRRecord::IdMask == PrepassLandscapeLane::IdMask && PrepassRecordId::SkinLast < TruePBRRecord::HairFilmId);

	RecordTable::RecordTable() :
		materials::RecordTable<PbrMaterial, TruePBRRecord::Row>(Records(), 0, &MakeTableRow)
	{}

	void RecordTable::Create()
	{
		materials::RecordTable<PbrMaterial, TruePBRRecord::Row>::Create("TruePBR/Records", PrepassRecordId::TruePBROverflowLast + 1);
		MarkRow(TruePBRRecord::LandscapeGlintId);
	}
}
