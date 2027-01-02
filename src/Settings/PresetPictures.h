#pragma once

#include "Settings/PresetFile.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cs
{
	// One kind of picture a preset can have.
	struct PictureSlot
	{
		std::string_view key;
		std::string_view label;
		// An export's file name, without a number or an extension.
		std::string_view stem;
		bool several = false;
	};

	enum PictureKind : std::size_t
	{
		kLogo,
		kCover,
		kScreenshots,
		kPictureKinds
	};

	inline constexpr std::array<PictureSlot, kPictureKinds> kPictureSlots{ {
		{ "logo", "Logo", "logo" },
		{ "cover", "Cover", "cover" },
		{ "screenshots", "Screenshots", "screenshot", true },
	} };

	// What the menu library can show.
	inline constexpr std::array<std::string_view, 8> kPictureExtensions{ ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tif", ".tiff", ".dds" };

	// Full paths, by PictureKind.
	using PictureFiles = std::array<std::vector<std::filesystem::path>, kPictureKinds>;

	// The folder beside the preset file, with the preset's name.
	std::filesystem::path PictureFolder(const std::filesystem::path& a_preset);
	PictureFiles FindPictures(const std::filesystem::path& a_preset, const PresetManifest& a_manifest);

	// Drops every name that could leave the folder or is no picture.
	void CheckPictures(PresetManifest& a_manifest, std::vector<std::string>& a_warnings);

	// Copies the files into the folder under fixed names and lists those.
	bool SavePictures(const std::filesystem::path& a_preset, const PictureFiles& a_files, PresetManifest& a_manifest, std::string& a_err);
	// Deletes what only a_old names; returns the files it could not delete.
	std::vector<std::filesystem::path> RemovePictures(const std::filesystem::path& a_preset, const PresetManifest& a_old, const PresetManifest& a_kept);
}
