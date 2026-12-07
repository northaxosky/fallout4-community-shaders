#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cs
{
	struct PresetMeta
	{
		std::string name;
		std::string identity;  // "B:" or "U:" plus lowercase name.
		std::filesystem::path path;
		bool builtin = false;
	};

	class PresetManager
	{
	public:
		static PresetManager& Get();

		void Refresh();

		const std::vector<PresetMeta>& List() const { return _entries; }

		// Identity is scope prefix plus lowercase name.
		const PresetMeta* FindByIdentity(std::string_view a_identity) const;

		const PresetMeta* FindByName(std::string_view a_name) const;

		// Failures preserve live state and prevent preset persistence.
		bool Apply(const PresetMeta& a_meta, std::string& a_err);

		// Recheck existence when overwrites are disabled.
		bool Save(const std::filesystem::path& a_path,
			std::string_view a_presetName,
			std::string& a_err,
			bool a_allowOverwrite = false);

		// Validates a_name, writes a new user preset and makes it active.
		bool SaveAs(std::string_view a_name, std::string& a_err);

		// Rewrites a user preset from live settings and keeps it active.
		bool Overwrite(const PresetMeta& a_meta, std::string& a_err);

		bool Delete(const PresetMeta& a_meta, std::string& a_err) const;

		void Select(const PresetMeta& a_meta);
		void ClearActive();

		void ResolveAndApplyBootPreset();

		std::string activeIdentity;  // Survives Refresh().
		std::string activeName;
		bool autoLoadOnBoot;
		std::string pendingComboIdentity;  // Selection changes only after Load.
		std::string lastError;

		// Preserve sibling config tables while saving presets.
		bool SaveCoreConfig();

	private:
		PresetManager();

		void LoadCoreConfig();
		std::vector<PresetMeta> _entries;
	};

	// Names use 1-64 safe characters and cannot collide or equal "Builtin".
	bool ValidatePresetName(std::string_view a_name,
		const std::vector<PresetMeta>& a_existing,
		std::string& a_err);

	std::string MakePresetIdentity(char a_scope, std::string_view a_name);
}
