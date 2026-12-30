#pragma once

#include "RE/B/BGSKeyword.h"
#include "RE/T/TESForm.h"
#include "RE/T/TESRace.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace cs::engine
{
	// Race keywords found once by editor ID, so a draw compares pointers only.
	template <std::size_t N>
	class RaceKeywords
	{
	public:
		consteval explicit RaceKeywords(const std::array<std::string_view, N>& a_names) :
			_names(a_names) {}

		// Call after data load. Returns the missing editor ID, or empty.
		[[nodiscard]] std::string_view Resolve()
		{
			_resolved = false;
			for (std::size_t i = 0; i < N; ++i) {
				_keywords[i] = RE::TESForm::GetFormByEditorID<RE::BGSKeyword>(_names[i]);
				if (!_keywords[i])
					return _names[i];
			}
			_resolved = true;
			return {};
		}

		[[nodiscard]] bool Resolved() const noexcept { return _resolved; }

		[[nodiscard]] bool HasAny(const RE::TESRace& a_race) const noexcept
		{
			return _resolved && std::ranges::any_of(_keywords, [&](const RE::BGSKeyword* a_keyword) { return a_race.HasKeyword(a_keyword); });
		}

	private:
		std::array<std::string_view, N> _names;
		std::array<const RE::BGSKeyword*, N> _keywords{};
		bool _resolved = false;
	};
}
