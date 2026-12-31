#include "SkinCharacters.h"

#include "Log.h"
#include "Utils/DirectoryScan.h"
#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"
#include "World/FormKey.h"

#include "RE/P/PlayerCharacter.h"
#include "RE/T/TESNPC.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <utility>

namespace cs::features::skin
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skin");

		constexpr const char* kDirectory = "Data\\F4SE\\Plugins\\FO4CommunityShaders\\AdvancedSkin\\Characters";
		constexpr std::uintmax_t kMaxFileSize = 1024 * 1024;
		constexpr RE::TESFormID kPlayerRecord = 0x7;

		std::expected<Character, std::string> ReadCharacter(const std::filesystem::path& a_path)
		{
			std::error_code ec;
			if (std::filesystem::file_size(a_path, ec) > kMaxFileSize)
				return std::unexpected(ec ? "the file cannot be read" : "the file is larger than 1 MiB");
			std::ifstream stream(a_path, std::ios::binary);
			const std::string text(std::istreambuf_iterator<char>(stream), {});
			if (!stream)
				return std::unexpected("the file cannot be read");
			auto character = ParseCharacter(text);
			if (!character || character->target == kPlayerTarget)
				return character;
			const auto* record = engine::LookupFormKey(character->target);
			if (!record || !record->As<RE::TESNPC>())
				return std::unexpected(std::format("'{}' is no NPC of a loaded plugin", character->target));
			// A light plugin's ids are shorter than the file may write them.
			character->target = record->GetFormID() == kPlayerRecord ? std::string(kPlayerTarget) : engine::FormKey(record);
			return character;
		}
	}

	void SkinCharacters::Load()
	{
		_characters.clear();
		_problems.clear();
		// By lowercase name, so the last of two files for one character wins.
		std::map<std::string, std::filesystem::path> files;
		std::error_code ec;
		util::ForEachDirectoryEntry(kDirectory, ec, [&](const std::filesystem::directory_entry& a_entry) {
			auto name = util::ToLowerAscii(util::PathToUtf8(a_entry.path().filename()));
			if (name.ends_with(".json"))
				files.emplace(std::move(name), a_entry.path());
		});
		std::map<std::string, std::string> used;
		for (const auto& [name, path] : files) {
			auto character = ReadCharacter(path);
			if (!character) {
				_problems.push_back(std::format("{}: {}", name, character.error()));
				continue;
			}
			if (const auto [other, added] = used.try_emplace(character->target, name); !added)
				_problems.push_back(std::format("{}: {} is for the same character and wins", std::exchange(other->second, name), name));
			_characters.insert_or_assign(character->target, std::move(*character));
		}
		for (const auto& problem : _problems)
			L->warn("Skin character file is not applied: {}", problem);
		L->info("{} skin character files in use.", _characters.size());
	}

	const Character* SkinCharacters::Find(const RE::Actor* a_actor) const
	{
		if (!a_actor || _characters.empty())
			return nullptr;
		const auto find = [&](const std::string& a_target) {
			const auto found = _characters.find(a_target);
			return found != _characters.end() ? &found->second : nullptr;
		};
		if (a_actor == RE::PlayerCharacter::GetSingleton())
			return find(std::string(kPlayerTarget));
		// A leveled actor's own record is temporary; its face's record is not.
		const auto* npc = a_actor->GetNPC();
		for (const auto* record : { npc, npc ? npc->GetRootFaceNPC() : nullptr }) {
			if (const auto key = engine::FormKey(record); !key.empty())
				return find(key);
		}
		return nullptr;
	}
}
