#include "SkinCharacters.h"

#include "Log.h"
#include "Materials/MaterialFile.h"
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

		std::filesystem::path NewFile(const std::string& a_target)
		{
			return std::filesystem::path(kDirectory) / util::PathFromUtf8(a_target + ".json");
		}

		std::expected<std::string, std::string> ReadText(const std::filesystem::path& a_path)
		{
			std::error_code ec;
			if (std::filesystem::file_size(a_path, ec) > kMaxFileSize)
				return std::unexpected(ec ? "the file cannot be read" : "the file is larger than 1 MiB");
			std::ifstream stream(a_path, std::ios::binary);
			std::string text(std::istreambuf_iterator<char>(stream), {});
			if (!stream)
				return std::unexpected("the file cannot be read");
			return text;
		}

		std::expected<Character, std::string> ReadCharacter(const std::filesystem::path& a_path)
		{
			auto character = ReadText(a_path).and_then([](const std::string& a_text) { return ParseCharacter(a_text); });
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
			_characters.insert_or_assign(character->target, Entry{ *character, *character, path });
		}
		for (const auto& problem : _problems)
			L->warn("Skin character file is not applied: {}", problem);
		L->info("{} skin character files in use.", _characters.size());
	}

	std::string SkinCharacters::TargetOf(const RE::Actor* a_actor)
	{
		if (!a_actor)
			return {};
		if (a_actor == RE::PlayerCharacter::GetSingleton())
			return std::string(kPlayerTarget);
		// A leveled actor's own record is temporary; its face's record is not.
		const auto* npc = a_actor->GetNPC();
		for (const auto* record : { npc, npc ? npc->GetRootFaceNPC() : nullptr }) {
			if (auto key = engine::FormKey(record); !key.empty())
				return key;
		}
		return {};
	}

	const Character* SkinCharacters::Find(const RE::Actor* a_actor) const
	{
		if (_characters.empty())
			return nullptr;
		const auto found = _characters.find(TargetOf(a_actor));
		return found != _characters.end() ? &found->second.shown : nullptr;
	}

	Character SkinCharacters::Shown(const std::string& a_target) const
	{
		const auto found = _characters.find(a_target);
		return found != _characters.end() ? found->second.shown : Character{ .target = a_target };
	}

	Character SkinCharacters::Saved(const std::string& a_target) const
	{
		const auto found = _characters.find(a_target);
		return found != _characters.end() ? found->second.saved : Character{ .target = a_target };
	}

	std::filesystem::path SkinCharacters::File(const std::string& a_target) const
	{
		const auto found = _characters.find(a_target);
		return found != _characters.end() ? found->second.file : NewFile(a_target);
	}

	std::vector<Character> SkinCharacters::All() const
	{
		std::vector<Character> all;
		for (const auto& [target, entry] : _characters)
			all.push_back(entry.shown);
		return all;
	}

	void SkinCharacters::Preview(Character a_character)
	{
		std::erase_if(a_character.materials, [](const auto& a_item) { return a_item.second.Empty(); });
		const auto [entry, added] = _characters.try_emplace(a_character.target);
		if (added) {
			entry->second.saved.target = a_character.target;
			entry->second.file = NewFile(a_character.target);
		}
		entry->second.shown = std::move(a_character);
	}

	std::expected<void, std::string> SkinCharacters::Save(const Character& a_character)
	{
		const auto file = File(a_character.target);
		std::error_code ec;
		const auto previous = std::filesystem::exists(file, ec) ? ReadText(file) : std::string{};
		const auto saved = previous.and_then([&](const std::string& a_text) { return EncodeCharacter(a_text, a_character); })
		                       .and_then([&](const std::string& a_text) { return materials::WriteMaterialFile(file, a_text); });
		if (saved) {
			Preview(a_character);
			_characters[a_character.target].saved = a_character;
		}
		return saved;
	}
}
