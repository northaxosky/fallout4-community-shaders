#include "RecordTextures.h"

#include "LoadNotices.h"
#include "Log.h"
#include "LogThrottle.h"
#include "Render/Engine.h"
#include "TextureSetHooks.h"

#include "RE/B/BSShaderManager.h"

#include <format>

namespace cs::features::true_pbr
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.truepbr");

		struct RecordTextureSpec
		{
			engine::PrepassRecordTexture target;
			PbrTexture source;
			bool srgb;
			std::uint32_t features;  // read by any of these; 0 is every record
		};

		constexpr std::array kRecordTextures{
			RecordTextureSpec{ engine::PrepassRecordTexture::kDisplacement, PbrTexture::kDisplacement, false, 0 },
			RecordTextureSpec{ engine::PrepassRecordTexture::kFeatures0, PbrTexture::kFeatures0, true, feature::kSubsurface | feature::kTwoLayer },
			RecordTextureSpec{ engine::PrepassRecordTexture::kFeatures1, PbrTexture::kFeatures1, false, feature::kTwoLayer },
			RecordTextureSpec{ engine::PrepassRecordTexture::kFeatures1, PbrTexture::kFeatures1, true, feature::kFuzz }
		};

		void Warn(const MaterialRecord& a_record, PbrTexture a_source, const std::string& a_path)
		{
			const auto reason = std::format("the {} texture '{}' did not load", kTextureSlots[static_cast<std::size_t>(a_source)].name, a_path);
			if (Notices().Warn(a_record.name, reason))
				L->warn("TruePBR material '{}': {}; it renders without it.", a_record.name, reason);
		}
	}

	RE::NiPointer<RE::NiTexture> RequestRecordTexture(const MaterialRecord& a_record, PbrTexture a_source, bool a_srgb)
	{
		const auto& path = a_record.material.Texture(a_source);
		if (path.empty())
			return nullptr;
		auto texture = engine::LoadGameTexture(path, a_srgb);
		if (!texture)
			Warn(a_record, a_source, path);
		return texture;
	}

	RecordTextureSet RequestRecordTextures(const MaterialRecord& a_record)
	{
		RecordTextureSet textures;
		for (const auto& spec : kRecordTextures) {
			if (spec.features != 0 && (a_record.material.featureFlags & spec.features) == 0)
				continue;
			textures[static_cast<std::size_t>(spec.target)] = RequestRecordTexture(a_record, spec.source, spec.srgb);
		}
		return textures;
	}

	const MaterialRecord* FindLandscapeRecord(const RE::BGSTextureSet& a_set, RE::NiPointer<RE::NiTexture>& a_rmaos)
	{
		const auto* record = FindTextureSetRecord(a_set);
		// The landscape lane holds 15 bits; live draws keep the old id's row.
		if (record && record->id > PrepassLandscapeLane::IdMask && !(record = Records().MoveToMain(*record))) {
			CS_LOG_ONCE_BY_KEY_GLOBAL(L, spdlog::level::warn, 0, "Too many PBR materials: ground texture sets such as '{}' keep the game's shading.", a_set.materialData.materialPath.c_str());
			return nullptr;
		}
		if (record)
			a_rmaos = RequestRecordTexture(*record, PbrTexture::kRmaos, false);
		return a_rmaos ? record : nullptr;
	}
}
