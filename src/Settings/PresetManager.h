#pragma once

#include "Settings/PresetPictures.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace cs
{
	class Feature;

	// What Export writes.
	struct PresetExport
	{
		std::string name;
		// The picture names come from `pictures`.
		PresetManifest manifest;
		// By PictureKind; unset keeps what a replaced preset has.
		std::array<std::optional<std::vector<std::filesystem::path>>, kPictureKinds> pictures;
		// Config keys.
		std::set<std::string, std::less<>> features;
		// Every keyed section of those features.
		bool keyedSections = true;
	};

	// Everything that takes a_err runs at the frame boundary.
	class PresetManager
	{
	public:
		static PresetManager& Get();

		// Before the features configure: they start on the stack's values.
		void LoadAtBoot();

		const std::vector<Preset>& List() const { return _presets; }
		// Changes whenever the preset files are reread.
		std::uint32_t Revision() const { return _revision; }
		const Preset* Find(std::string_view a_identity) const;
		// Lowest priority first; may name presets that are not installed now.
		const settings::StringList& Enabled() const { return _enabled; }
		bool IsEnabled(std::string_view a_identity) const;

		// Lands on top of the others. The player's changes stay above it.
		bool Enable(std::string_view a_identity, std::string& a_err);
		bool Disable(std::string_view a_identity, std::string& a_err);
		// One step up or down the stack.
		bool Move(std::string_view a_identity, bool a_raise, std::string& a_err);
		// Drops the player's changes to everything the preset sets.
		bool UseValues(std::string_view a_identity, std::string& a_err);
		// Rereads the preset files.
		bool Reload(std::string& a_err);
		bool Delete(std::string_view a_identity, std::string& a_err);

		// Loaded features whose settings a preset can hold.
		static std::vector<Feature*> ExportableFeatures();
		// Writes a user preset; a replaced one keeps its unexportable features.
		bool Export(const PresetExport& a_export, bool a_replace, std::string& a_err);

	private:
		void Refresh();
		void InstallBase() const;
		bool SaveStack(std::string& a_err) const;
		// Hands the values that the presets now give over to them.
		static bool DropBaseEdits(std::string& a_err);
		// Saves the stack and makes it live; restores the old one on failure.
		bool Apply(settings::StringList a_enabled, std::string& a_err);

		std::vector<Preset> _presets;
		std::uint32_t _revision = 0;
		settings::StringList _enabled;
	};
}
