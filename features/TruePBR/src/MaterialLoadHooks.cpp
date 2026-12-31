#include "MaterialLoadHooks.h"

#include "Format/PbrJson.h"
#include "LoadNotices.h"
#include "Log.h"
#include "LogThrottle.h"
#include "MaterialRegistry.h"
#include "Render/HookRegistry.h"
#include "ShaderDataSwap.h"
#include "Utils/StringCompare.h"

#include "RE/B/BSMaterialDB.h"
#include "RE/B/BSShaderData.h"

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cs::features::true_pbr
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.truepbr");

		// LoadFromJSONStream has no name of its own; Create is its only caller.
		thread_local const char* t_resourceName = nullptr;

		void Reject(const std::string& a_name, const std::string& a_reason)
		{
			if (Notices().Reject(a_name, a_reason))
				L->warn("TruePBR material '{}' is not applied: {}", a_name, a_reason);
		}

		// Mesh tail: only a lighting texture set can take the swap.
		void ApplyDecoded(RE::BSShaderData& a_data, const std::string& a_name, DecodeResult a_decoded)
		{
			if (!a_data.textureSet) {
				Reject(a_name, "the vanilla keys give no texture set");
				return;
			}
			if (a_data.skinTint || a_data.facegen) {
				Reject(a_name, "the vanilla keys make it skin tint or facegen, which stay vanilla");
				return;
			}
			if (const auto* record = IngestDecoded(a_name, std::move(a_decoded)))
				ShaderDataSwap(a_data, *record);
		}

		bool NamesTruePbr(std::string_view a_text)
		{
			constexpr std::string_view key = "TruePBR";
			for (std::size_t at = 0; at + key.size() <= a_text.size(); ++at)
				if (util::EqualsIgnoreCase(a_text.substr(at, key.size()), key))
					return true;
			return false;
		}

		// a_loaded: the engine parsed the vanilla keys of the same text.
		void ApplyJson(RE::BSShaderData& a_data, const std::string& a_rawName, std::string_view a_text, bool a_loaded)
		{
			const auto name = CanonicalName(a_rawName);
			if (!name) {
				Reject(a_rawName, "the path has no materials\\ component");
				return;
			}
			if (!a_loaded) {
				const auto decoded = DecodeJsonMaterial(a_text, {});
				const auto why = decoded && !*decoded ? decoded->error() : std::string("the game cannot read the vanilla keys");
				Reject(*name, std::format("{} The game loaded default values.", why));
				return;
			}
			// Text that names TruePBR only inside a value carries no PBR material.
			if (auto decoded = DecodeJsonMaterial(a_text, VanillaValues(a_data)))
				ApplyDecoded(a_data, *name, std::move(*decoded));
		}

		struct DBTraits_Create
		{
			static void thunk(RE::BSTSmartPointer<RE::BSResource::Stream>& a_source, const char* a_name,
				RE::BSMaterialDB::DBTraits::ArgsType& a_args, RE::BSShaderData*& a_out)
			{
				const auto* outer = std::exchange(t_resourceName, a_name);
				func(a_source, a_name, a_args, a_out);
				t_resourceName = outer;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct BSShaderData_LoadFromJSONStream
		{
			static bool thunk(RE::BSShaderData* a_data, const char* a_text, RE::BSShaderManager::ShaderEnum a_family)
			{
				// Mods ship plain JSON BGSMs; only text naming TruePBR is kept for the decoder.
				std::optional<std::string> text;
				if (a_data && a_text && t_resourceName && NamesTruePbr(a_text))
					text.emplace(a_text);

				const bool loaded = func(a_data, a_text, a_family);
				if (!text)
					return loaded;

				const std::string rawName = t_resourceName;
				if (a_family != RE::BSShaderManager::ShaderEnum::kLighting) {
					CS_LOG_ONCE_BY_KEY_GLOBAL(L, spdlog::level::warn, rawName,
						"TruePBR material '{}' is not a lighting material and is left as its vanilla keys.", rawName);
					return loaded;
				}
				ApplyJson(*a_data, rawName, *text, loaded);
				return loaded;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	const MaterialRecord* IngestDecoded(const std::string& a_name, DecodeResult a_decoded)
	{
		if (!a_decoded) {
			Reject(a_name, a_decoded.error());
			return nullptr;
		}
		auto ingested = Records().Ingest(a_name, std::move(a_decoded->material));
		if (!ingested) {
			Reject(a_name, ingested.error().errors.front());
			return nullptr;
		}
		const auto* record = ingested->record;
		if (!record) {
			CS_LOG_ONCE_BY_KEY_GLOBAL(L, spdlog::level::warn, 0, "The PBR material table is full at {} files; '{}' and later ones keep the game's shading.", Records().Count(), a_name);
			return nullptr;
		}
		if (ingested->outcome == IngestOutcome::kPublished) {
			std::string warnings;
			for (const auto& unknown : a_decoded->unknown)
				warnings += std::format(" Unknown key '{}'.", unknown);
			for (const auto& warning : ingested->warnings)
				warnings += " " + warning;
			if (!warnings.empty())
				L->warn("TruePBR material '{}':{}", a_name, warnings);
			L->debug("TruePBR material '{}' is record {}.", a_name, record->id);
		} else if (ingested->outcome == IngestOutcome::kChangedOnDisk) {
			CS_LOG_ONCE_BY_KEY_GLOBAL(L, spdlog::level::warn, a_name,
				"TruePBR material '{}' changed on disk; restart to apply.", a_name);
		}
		return record;
	}

	bool InstallMaterialLoadHooks()
	{
		static bool create = false;
		static bool load = false;
		return engine::EnsureDetourInstalled<DBTraits_Create>(create, RE::ID::BSMaterialDB::DBTraits::Create, "BSMaterialDB::DBTraits::Create") &&
		       engine::EnsureDetourInstalled<BSShaderData_LoadFromJSONStream>(load, RE::ID::BSShaderData::LoadFromJSONStream, "BSShaderData::LoadFromJSONStream");
	}
}
