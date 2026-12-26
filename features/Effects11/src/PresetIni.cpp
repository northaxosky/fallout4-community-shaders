#include "PresetIni.h"

#include "Utils/Format.h"

#include <fstream>

namespace
{
	std::string Narrow(std::wstring_view a_text)
	{
		const int length = static_cast<int>(a_text.size());
		std::string result(WideCharToMultiByte(CP_ACP, 0, a_text.data(), length, nullptr, 0, nullptr, nullptr), '\0');
		WideCharToMultiByte(CP_ACP, 0, a_text.data(), length, result.data(), static_cast<int>(result.size()), nullptr, nullptr);
		return result;
	}

	std::wstring Widen(std::string_view a_text)
	{
		const int length = static_cast<int>(a_text.size());
		std::wstring result(MultiByteToWideChar(CP_ACP, 0, a_text.data(), length, nullptr, 0), L'\0');
		MultiByteToWideChar(CP_ACP, 0, a_text.data(), length, result.data(), static_cast<int>(result.size()));
		return result;
	}

	std::string_view Trim(std::string_view a_text)
	{
		constexpr auto spaces = " \t\r\n";
		const auto first = a_text.find_first_not_of(spaces);
		return first == a_text.npos ? std::string_view() : a_text.substr(first, a_text.find_last_not_of(spaces) - first + 1);
	}

	void AddEntry(auto& a_section, std::string_view a_line)
	{
		const auto equals = a_line.find('=');
		if (equals == std::string_view::npos)
			return;
		const auto key = Trim(a_line.substr(0, equals));
		auto value = Trim(a_line.substr(equals + 1));
		if (value.size() > 1 && (value.front() == '"' || value.front() == '\'') && value.front() == value.back())
			value = value.substr(1, value.size() - 2);
		a_section.indexByKey.try_emplace(Util::ToLower(std::string(key)), a_section.entries.size());
		a_section.entries.emplace_back(key, value);
	}

	/** @brief The strings of a double-null-terminated list; a_read fills a buffer and returns its size minus 2 when the list was cut. */
	template <typename Read>
	std::vector<std::string> ReadList(Read&& a_read)
	{
		std::vector<wchar_t> buffer(4096);
		DWORD length = 0;
		while ((length = a_read(buffer.data(), static_cast<DWORD>(buffer.size()))) == buffer.size() - 2)
			buffer.resize(buffer.size() * 4);

		// A section without a name leaves an empty string in the middle of the list
		std::vector<std::string> items;
		for (const wchar_t* item = buffer.data(); item < buffer.data() + length; item += wcslen(item) + 1)
			if (*item)
				items.push_back(Narrow(item));
		return items;
	}
}

PresetIni::PresetIni(const std::filesystem::path& a_path) :
	path(std::filesystem::absolute(a_path))
{
	for (auto& name : ReadList([&](wchar_t* a_buffer, DWORD a_size) { return GetPrivateProfileSectionNamesW(a_buffer, a_size, path.c_str()); }))
		if (sections.try_emplace(Util::ToLower(name)).second)
			sectionNames.push_back(std::move(name));
	sections.clear();

	// FO4: a UTF-8 byte-order mark can hide the first section from the profile functions.
	// Recover only that section. The rest still use the Windows reader.
	std::ifstream file(path, std::ios::binary);
	char mark[3]{};
	if (!file.read(mark, sizeof(mark)) || std::string_view(mark, sizeof(mark)) != "\xEF\xBB\xBF")
		return;

	std::string line;
	std::getline(file, line);
	const auto heading = Trim(line);
	const auto end = heading.find(']');
	if (!heading.starts_with('[') || end == heading.npos)
		return;
	const std::string first(Trim(heading.substr(1, end - 1)));
	if (first.empty())
		return;

	std::erase_if(sectionNames, [&](const auto& name) { return Util::IEquals(name, first); });
	sectionNames.insert(sectionNames.begin(), first);
	auto& section = sections[Util::ToLower(first)];
	while (std::getline(file, line)) {
		const auto entry = Trim(line);
		if (entry.starts_with('['))
			break;
		if (!entry.starts_with(';'))
			AddEntry(section, entry);
	}
}

const PresetIni::Section& PresetIni::GetSection(std::string_view a_section) const
{
	a_section = Trim(a_section);
	const auto [it, inserted] = sections.try_emplace(Util::ToLower(std::string(a_section)));
	auto& section = it->second;
	if (!inserted || std::ranges::none_of(sectionNames, [&](const std::string& a_name) { return Util::IEquals(a_name, a_section); }))
		return section;

	const auto name = Widen(a_section);
	for (const auto& line : ReadList([&](wchar_t* a_buffer, DWORD a_size) { return GetPrivateProfileSectionW(name.c_str(), a_buffer, a_size, path.c_str()); }))
		AddEntry(section, line);
	return section;
}

const std::string* PresetIni::Find(std::string_view a_section, std::string_view a_key) const
{
	const auto& section = GetSection(a_section);
	const auto it = section.indexByKey.find(Util::ToLower(std::string(Trim(a_key))));
	return it != section.indexByKey.end() ? &section.entries[it->second].second : nullptr;
}
