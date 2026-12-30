#pragma once

#include "Settings/SettingsMetadata.h"
#include "Settings/SettingsSchema.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cs::settings
{
	// One value per time of day.
	inline constexpr std::size_t kTimes = 8;

	// util::HexColor for packed bytes, red lowest; the top byte is dropped.
	std::string FormatColor(std::uint32_t a_packed);
	std::optional<std::uint32_t> ParseColor(std::string_view a_text);

	struct RowText
	{
		std::string key;
		std::string label;
		std::string help;
	};

	// Descriptions of a record's rows. A row by time is an array of kTimes.
	FieldView NumberRow(const RowText& a_text, const Range<float>& a_edit = {}, const Range<float>& a_accepted = {});
	FieldView IntegerRow(const RowText& a_text, const Range<std::int64_t>& a_edit, const Range<std::int64_t>& a_accepted);
	FieldView ToggleRow(const RowText& a_text);
	FieldView ColorRow(const RowText& a_text, bool a_byTime);
	// Another record by its form key; empty for none.
	FieldView LinkRow(const RowText& a_text);
	// The keys of other rows.
	FieldView NamesRow(const RowText& a_text);
}
