#pragma once

#include "SkinMaterial.h"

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

		// Null for an actor without a file or a stable record.
		[[nodiscard]] const Character* Find(const RE::Actor* a_actor) const;

		[[nodiscard]] std::size_t Count() const noexcept { return _characters.size(); }
		// The unused files, each with its reason.
		[[nodiscard]] const std::vector<std::string>& Problems() const noexcept { return _problems; }

	private:
		// By target.
		std::map<std::string, Character> _characters;
		std::vector<std::string> _problems;
	};
}
