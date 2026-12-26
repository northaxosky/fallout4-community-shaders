#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// FO4: the Win32 profile functions open and parse the whole file for every key, which took seconds for a preset with many weather files,
// and their narrow forms cannot name every folder. This reads each section once, through the wide functions, and answers as they do.
/** @brief One ini file of a preset, read section by section on first use. */
class PresetIni
{
public:
	explicit PresetIni(const std::filesystem::path& a_path);

	static void StripComment(std::string& text)
	{
		const auto start = text.find("//");
		if (start != text.npos && (!start || text[start - 1] == ' ' || text[start - 1] == '\t')) {
			text.erase(start);
			text.erase(text.find_last_not_of(" \t") + 1);
		}
	}

	const std::filesystem::path& GetPath() const { return path; }

	/** @brief The section names in file order; a repeated name is listed once, as only its first section is read. */
	const std::vector<std::string>& GetSectionNames() const { return sectionNames; }
	/** @brief A section's keys and values in file order; empty when the section is missing. */
	const std::vector<std::pair<std::string, std::string>>& GetEntries(std::string_view a_section) const { return GetSection(a_section).entries; }
	/** @brief The value of a section's first key with this name, ignoring case; null when it is missing. */
	const std::string* Find(std::string_view a_section, std::string_view a_key) const;

private:
	struct Section
	{
		std::vector<std::pair<std::string, std::string>> entries;
		std::unordered_map<std::string, size_t> indexByKey;
	};

	const Section& GetSection(std::string_view a_section) const;

	std::filesystem::path path;
	std::vector<std::string> sectionNames;
	mutable std::map<std::string, Section> sections;
};
