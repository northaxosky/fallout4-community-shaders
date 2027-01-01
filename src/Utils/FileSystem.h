#pragma once

#include "Utils/Format.h"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

// FO4: only the helpers F4CS sources call are ported from Skyrim's Utils/FileSystem.
namespace Util
{
	/**
	 * Path construction utilities for consistent file system path handling.
	 * Reduces repeated path construction and provides consistent path handling.
	 */
	namespace PathHelpers
	{
		/** @brief Preset library folders, relative to the CommunityShaders plugin directory. */
		constexpr const char* kEffects11PresetsSubdir = "Effects11/Presets";

		/**
		 * Gets the base Data directory path
		 * @return Current working directory / "Data"
		 */
		std::filesystem::path GetDataPath();

		/**
		 * Gets the CommunityShaders plugin directory path
		 * @return Data / "F4SE" / "Plugins" / "CommunityShaders"
		 */
		std::filesystem::path GetCommunityShaderPath();

		/**
		 * Gets the main Shaders directory path
		 * @return Data / "Shaders"
		 */
		std::filesystem::path GetShadersPath();

		/**
		 * Returns the real file system path to the current DLL module.
		 *
		 * This is useful when running under Mod Organizer 2 (MO2), which uses a virtual file system (VFS).
		 * Accessing files relative to the game's Data directory via VFS (e.g. "Data/Shaders") may not work
		 * outside the game process (e.g. from Windows Explorer or ShellExecute), since those paths don't
		 * exist on disk. This function bypasses VFS and returns the actual DLL path on disk.
		 *
		 * @return Absolute file system path to the current DLL module.
		 */
		std::filesystem::path GetCurrentModuleRealPath();

		/**
		 * Returns the real root directory of the mod, relative to the DLL path.
		  * @return <mod_root>.
		 */
		std::filesystem::path GetRootRealPath();

		/**
		 * Returns the real path to the Effects11 presets library (for Explorer / create_directories).
		 * @return  <mod_root> / "F4SE" / "Plugins" / "CommunityShaders" / "Effects11" / "Presets", or the in-game
		 *          path when the mod root is unknown
		 */
		std::filesystem::path GetEffects11PresetsRealPath();

		/**
		 * @brief Directories to scan for a CommunityShaders subfolder: the Data (VFS) path, then the mod's
		 * real folder when distinct, since MO2 hides folders created there mid-session from the VFS.
		 * @param relativePath Path under CommunityShaders, e.g. "Presets".
		 */
		std::vector<std::filesystem::path> GetCommunityShaderScanRoots(const std::filesystem::path& relativePath);

		/** @brief A path as UTF-8. path::string() converts through the ANSI code page, which mangles or throws
		 *  on names outside it, while pack ids, JSON and ImGui all carry UTF-8. */
		std::string ToUtf8(const std::filesystem::path& path);
		/** @brief A path from UTF-8 text; a path built from std::string reads it in the ANSI code page. */
		std::filesystem::path FromUtf8(std::string_view text);

		/** @brief Path overload: reads the native name, since path::string() throws outside the ANSI code page. */
		bool IsHiddenLibraryEntry(const std::filesystem::path& name);

		/** @brief Visible child folders (or files) of a CommunityShaders subfolder across every scan root; first root wins. */
		std::vector<std::filesystem::path> ListCommunityShaderEntries(const std::filesystem::path& relativePath, bool directories);
	}

	/**
	 * File system utilities for safe file operations
	 */
	namespace FileHelpers
	{
		/**
		 * Ensures a directory exists, creating it if necessary with proper error handling
		 * @param path The directory path to ensure exists
		 */
		void EnsureDirectoryExists(const std::filesystem::path& path);

		/**
		 * Replaces Windows-invalid filename characters with underscore.
		 * @param name Filename or path component to sanitize
		 * @return Sanitized string safe for use as a filename
		 */
		std::string SanitizeFileName(std::string name);

		/**
		 * @brief Writes to a sibling temporary, then replaces the target, so a failure never leaves a truncated file.
		 * @param context Human-readable description used in log messages
		 * @return true when the target now holds the new contents
		 */
		bool WriteFileAtomically(const std::filesystem::path& path, std::string_view content, std::string_view context);

		/**
		 * @brief Parses a JSON file (instantiated for nlohmann::json and nlohmann::ordered_json).
		 * @param context Human-readable description used in the log message
		 * @param maxBytes Larger files are rejected; 0 means unbounded
		 * @param error Receives the reason when the file exists but is rejected; untouched when it cannot be opened
		 * @return The document, or nullopt when the file cannot be opened, is too large, or cannot be parsed
		 */
		template <class Json = nlohmann::json>
		std::optional<Json> ReadJsonFile(const std::filesystem::path& path, std::string_view context, std::uintmax_t maxBytes = 0, std::string* error = nullptr);
	}
}
