#include "RecordTable.h"

#include "Render/PrepassLane.h"
#include "Utils/CSBuffer.h"

#include <d3d11.h>

#include <array>
#include <utility>
#include <vector>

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
			return { .flags = TruePBRRecord::Valid | TruePBRRecord::Glint, .thinSurfaceSpecularWeight = 1.0f };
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

	static_assert(TruePBRRecord::IdMask == PrepassLandscapeLane::IdMask && MaterialRegistry::kCapacity == TruePBRRecord::HairFilmId);

	RecordTable::RecordTable() = default;
	RecordTable::~RecordTable() = default;

	void RecordTable::Create()
	{
		constexpr auto rows = TruePBRRecord::IdMask + 1;
		_buffer = std::make_unique<buffer::StructuredBuffer>(
			buffer::StructuredBufferDesc<TruePBRRecord::Row>(rows, false), rows);
		_buffer->CreateSRV();
		_buffer->SetName("TruePBR/Records");
		_uploaded = 0;
		_dirty.insert(TruePBRRecord::LandscapeGlintId);
	}

	void RecordTable::Upload(ID3D11DeviceContext* a_context)
	{
		if (!_buffer || !a_context)
			return;
		const auto count = Records().Count();
		// Ids are 1-based, so the next row follows the uploaded count.
		UploadRows(a_context, _uploaded + 1, count);
		for (const auto id : _dirty)
			UploadRows(a_context, id, id);
		_uploaded = count;
		_dirty.clear();
	}

	void RecordTable::UploadRows(ID3D11DeviceContext* a_context, std::size_t a_first, std::size_t a_last)
	{
		if (a_first > a_last)
			return;
		std::vector<TruePBRRecord::Row> rows;
		rows.reserve(a_last - a_first + 1);
		for (auto id = a_first; id <= a_last; ++id) {
			const auto* material = Material(static_cast<RecordId>(id));
			rows.push_back(id == TruePBRRecord::LandscapeGlintId ? LandscapeGlintRow() : material ? MakeRecordRow(*material) :
																									TruePBRRecord::Row{});
		}
		const D3D11_BOX box{
			.left = static_cast<UINT>(a_first * sizeof(TruePBRRecord::Row)),
			.top = 0,
			.front = 0,
			.right = static_cast<UINT>((a_last + 1) * sizeof(TruePBRRecord::Row)),
			.bottom = 1,
			.back = 1
		};
		a_context->UpdateSubresource(_buffer->Resource(), 0, &box, rows.data(), 0, 0);
	}

	const PbrMaterial* RecordTable::Material(RecordId a_id) const
	{
		if (const auto edit = _edits.find(a_id); edit != _edits.end())
			return &edit->second;
		const auto* record = Records().Get(a_id);
		return record ? &record->material : nullptr;
	}

	void RecordTable::Edit(RecordId a_id, PbrMaterial a_material)
	{
		_edits.insert_or_assign(a_id, std::move(a_material));
		_dirty.insert(a_id);
	}

	ID3D11ShaderResourceView* RecordTable::SRV() const noexcept
	{
		return _buffer ? _buffer->SRV() : nullptr;
	}
}
