#pragma once

#include <filesystem>
#include <system_error>

namespace cs::util
{
	// Range-for over directory_iterator throws when an increment fails.
	template <class Visitor>
	void ForEachDirectoryEntry(const std::filesystem::path& a_directory, std::error_code& a_error, Visitor&& a_visit)
	{
		for (std::filesystem::directory_iterator it(a_directory, a_error), end; !a_error && it != end; it.increment(a_error))
			a_visit(*it);
	}
}
