#pragma once

#include "SkinMaterial.h"

#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace RE
{
	class Actor;
}

namespace cs::features::skin
{
	// The files that give one character its own skin. Main thread.
	class SkinCharacters
	{
	public:
		// Reads every file again; needs the loaded plugins.
		void Load();

		// The target that names an actor; empty without a stable record.
		[[nodiscard]] static std::string TargetOf(const RE::Actor* a_actor);
		// Null for an actor without a file or a stable record.
		[[nodiscard]] const Character* Find(const RE::Actor* a_actor) const;

		// As shown, unsaved edits included; without values when there is no file.
		[[nodiscard]] Character Shown(const std::string& a_target) const;
		// As last read or written.
		[[nodiscard]] Character Saved(const std::string& a_target) const;
		[[nodiscard]] std::filesystem::path File(const std::string& a_target) const;
		[[nodiscard]] std::vector<Character> All() const;

		void Preview(Character a_character);
		// Shows the character too.
		[[nodiscard]] std::expected<void, std::string> Save(const Character& a_character);

		[[nodiscard]] std::size_t Count() const noexcept { return _characters.size(); }
		// The unused files, each with its reason.
		[[nodiscard]] const std::vector<std::string>& Problems() const noexcept { return _problems; }

	private:
		struct Entry
		{
			Character shown;
			Character saved;
			std::filesystem::path file;
		};

		// By target.
		std::map<std::string, Entry> _characters;
		std::vector<std::string> _problems;
	};
}
