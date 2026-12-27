#pragma once

#include <set>
#include <string>

namespace RE
{
	class TESForm;
}

namespace cs
{
	class Feature;
}

namespace cs::profiles
{
	class Profiles;
}

namespace cs::features::cs_editor
{
	// Edits and persists each feature's overrides for one form.
	class OverrideEditor
	{
	public:
		struct Scope
		{
			const char* id;
			const char* title;
			const char* noun;
			const char* hint;
			profiles::Profiles* (Feature::*profiles)();
		};

		explicit OverrideEditor(const Scope& a_scope) :
			_scope(a_scope) {}

		void Draw(const RE::TESForm* a_form);

	private:
		Scope _scope;
		std::string _error;
		// Features with live overrides not yet written to the TOML.
		std::set<std::string, std::less<>> _unsaved;
	};
}
