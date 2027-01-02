#pragma once

#include <string>
#include <string_view>

namespace RE
{
	class TESForm;
}

namespace cs::engine
{
	// FO4 drops most editor IDs; tracked types are cached as they load.
	void InstallEditorIDCache();

	// Empty for untracked or unnamed forms.
	std::string_view GetEditorID(const RE::TESForm* a_form) noexcept;

	// "EditorID (form key)", or the key alone when the editor ID is unknown.
	std::string DescribeForm(const RE::TESForm* a_form);
}
