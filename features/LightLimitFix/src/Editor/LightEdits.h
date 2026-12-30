#pragma once

#include "Authoring/LightAuthoring.h"
#include "Settings/FeatureConfig.h"

#include <filesystem>
#include <string>
#include <vector>

namespace cs::features::light_limit_fix
{
	// The editor's own light file and its live copy; main thread only.
	class LightEdits
	{
	public:
		using Definitions = std::vector<LightDefinition>;
		using Apply = void (*)(const Definitions&);

		LightEdits(std::filesystem::path a_directory, Apply a_apply) :
			_directory(std::move(a_directory)), _apply(a_apply) {}

		void Load(Definitions a_saved, std::string a_error);

		const Definitions& Get() const noexcept { return _live; }
		// Why the file cannot be edited; empty when it can.
		const std::string& Error() const noexcept { return _error; }

		// Shows the values at the next frame boundary without saving them.
		void Preview(Definitions a_definitions);
		// Saves the shown values as one undo step, which a_label names.
		feature_config::WriteResult Commit(std::string a_label);

	private:
		feature_config::WriteResult Save(const Definitions& a_definitions);

		std::filesystem::path _directory;
		Apply _apply;
		Definitions _live, _saved;
		std::string _error;
	};
}
