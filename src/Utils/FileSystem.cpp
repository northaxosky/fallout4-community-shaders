#include "Utils/FileSystem.h"
#include <Windows.h>
#include <filesystem>
#include <fstream>
#include <psapi.h>

namespace
{
	auto* L = cs::log::Get("cs.util");
}

namespace Util
{
	// Path helper utilities implementation
	namespace PathHelpers
	{
		std::filesystem::path GetDataPath()
		{
			try {
				// Get the current process (game) executable path
				wchar_t buffer[MAX_PATH];
				DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
				if (length == 0 || length == MAX_PATH) {
					throw std::runtime_error("Failed to get module filename");
				}

				auto executablePath = std::filesystem::path(buffer);

				auto gamePath = executablePath.parent_path();
				auto dataPath = gamePath / "Data";
				return dataPath;
			} catch (const std::exception& e) {
				// Fallback to current_path if Windows API method fails
				L->warn("Failed to get game path via Windows API, falling back to current_path: {}", e.what());
				return std::filesystem::current_path() / "Data";
			}
		}

		std::filesystem::path GetCommunityShaderPath()
		{
			// FO4: F4SE plugins keep their data under Data\F4SE\Plugins.
			return GetDataPath() / "F4SE" / "Plugins" / "CommunityShaders";
		}

		std::filesystem::path GetShadersPath()
		{
			return GetDataPath() / "Shaders";
		}

		std::filesystem::path GetCurrentModuleRealPath()
		{
			try {
				HMODULE selfModule = nullptr;
				if (!GetModuleHandleExW(
						GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
						reinterpret_cast<LPCWSTR>(&GetCurrentModuleRealPath),
						&selfModule)) {
					return {};
				}
				wchar_t buffer[MAX_PATH]{};
				DWORD size = GetModuleFileNameExW(GetCurrentProcess(), selfModule, buffer, MAX_PATH);
				if (size == 0 || size == MAX_PATH) {
					throw std::runtime_error("Failed to get module filename");
				}
				return std::filesystem::path(buffer);
			} catch (const std::exception& e) {
				L->error("GetCurrentModuleRealPath: Exception caught: {}", e.what());
				return {};
			}
		}

		std::filesystem::path GetRootRealPath()
		{
			static std::filesystem::path cachedPath = []() {
				std::filesystem::path dllPath = GetCurrentModuleRealPath();
				if (dllPath.empty())
					return std::filesystem::path{};
				return dllPath.parent_path().parent_path().parent_path();
			}();
			return cachedPath;
		}

		namespace
		{
			/** @brief A CommunityShaders subfolder under the real mod root, or its in-game path when the root is unknown. */
			std::filesystem::path GetCommunityShaderRealPath(const std::filesystem::path& relativePath)
			{
				const auto realRoot = GetRootRealPath();
				// FO4: the plugin DLL sits in <mod_root>\F4SE\Plugins.
				return realRoot.empty() ? GetCommunityShaderPath() / relativePath :
				                          realRoot / "F4SE" / "Plugins" / "CommunityShaders" / relativePath;
			}
		}

		std::filesystem::path GetEffects11PresetsRealPath()
		{
			return GetCommunityShaderRealPath(kEffects11PresetsSubdir);
		}

		std::vector<std::filesystem::path> GetCommunityShaderScanRoots(const std::filesystem::path& relativePath)
		{
			std::vector<std::filesystem::path> roots{ GetCommunityShaderPath() / relativePath };
			if (const auto realRoot = GetRootRealPath(); !realRoot.empty()) {
				// FO4: the plugin DLL sits in <mod_root>\F4SE\Plugins.
				auto realPath = realRoot / "F4SE" / "Plugins" / "CommunityShaders" / relativePath;
				std::error_code ec;
				if (!std::filesystem::equivalent(roots.front(), realPath, ec))
					roots.push_back(std::move(realPath));
			}
			return roots;
		}

		std::string ToUtf8(const std::filesystem::path& path)
		{
			const auto text = path.u8string();
			return { reinterpret_cast<const char*>(text.data()), text.size() };
		}

		std::filesystem::path FromUtf8(std::string_view text)
		{
			return std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size());
		}

		namespace
		{
			bool IsHiddenLibraryPrefix(wchar_t first)
			{
				return first == L'_' || first == L'.';
			}
		}

		bool IsHiddenLibraryEntry(const std::filesystem::path& name)
		{
			const auto& native = name.native();
			return !native.empty() && IsHiddenLibraryPrefix(native.front());
		}

		std::vector<std::filesystem::path> ListCommunityShaderEntries(const std::filesystem::path& relativePath, bool directories)
		{
			std::vector<std::filesystem::path> found;
			const auto isListed = [&](const std::filesystem::path& name) {
				return std::ranges::any_of(found, [&](const auto& path) {
					return _wcsicmp(path.filename().c_str(), name.c_str()) == 0;
				});
			};
			for (const auto& root : GetCommunityShaderScanRoots(relativePath)) {
				std::error_code ec;
				for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
					std::error_code typeEc;
					const bool wantedType = directories ? entry.is_directory(typeEc) : entry.is_regular_file(typeEc);
					const auto name = entry.path().filename();
					if (wantedType && !name.empty() && !IsHiddenLibraryEntry(name) && !isListed(name))
						found.push_back(entry.path());
				}
			}
			return found;
		}
	}

	// File system utilities implementation
	namespace FileHelpers
	{
		void EnsureDirectoryExists(const std::filesystem::path& path)
		{
			std::error_code ec;
			std::filesystem::create_directories(path, ec);
			if (ec) {
				L->warn("Failed to create directory '{}': {}", Util::PathHelpers::ToUtf8(path), ec.message());
			}
		}

		std::string SanitizeFileName(std::string name)
		{
			// Trim
			constexpr std::string_view trimLeadingChars = " \t\r\n\v\f-";
			auto first = name.find_first_not_of(trimLeadingChars);
			if (first == std::string::npos)
				return "";
			constexpr std::string_view trimTrailingChars = " \t\r\n\v\f.";
			// Nothing but dots and spaces would leave "." or "..", which name a directory rather than a file.
			const auto last = name.find_last_not_of(trimTrailingChars);
			if (last == std::string::npos || last < first)
				return "";
			name = name.substr(first, last - first + 1);

			// Replace invalid characters
			std::replace_if(name.begin(), name.end(), [](char c) {
				auto u = static_cast<unsigned char>(c);
				// Only perform "illegal" checks if it's a standard ASCII character (0-127)
				if (u < 128u) {
					return c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' ||
					       c == '"' || c == '<' || c == '>' || c == '|' ||
					       u < 32u || u == 127u;
				}
				return false; }, '_');

			// Windows reserved device names
			static constexpr const char* reserved[] = {
				"CON", "PRN", "AUX", "NUL",
				"COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
				"LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
			};

			for (const char* r : reserved) {
				if (Util::IEquals(name, r)) {
					name += '_';
					break;
				}
			}

			// Limit length, backing off to a UTF-8 lead byte so no character is cut in half.
			constexpr size_t kMaxFileNameBytes = 255;
			if (name.length() > kMaxFileNameBytes) {
				constexpr unsigned char kContinuationMask = 0xC0, kContinuationBits = 0x80;
				size_t length = kMaxFileNameBytes;
				while (length > 0 && (static_cast<unsigned char>(name[length]) & kContinuationMask) == kContinuationBits)
					--length;
				name.resize(length);
			}

			return name;
		}

		namespace
		{
			/** @brief Truncating binary write; true only when the file opened, wrote and closed without error. */
			bool WriteRawContent(const std::filesystem::path& path, std::string_view content)
			{
				std::ofstream file(path, std::ios::binary | std::ios::trunc);
				if (!file.is_open())
					return false;
				file.write(content.data(), static_cast<std::streamsize>(content.size()));
				file.close();
				return !file.fail();
			}
		}

		bool WriteFileAtomically(const std::filesystem::path& path, std::string_view content, std::string_view context)
		{
			std::error_code ec;
			if (!path.parent_path().empty()) {
				std::filesystem::create_directories(path.parent_path(), ec);
				if (ec) {
					L->error("Could not create directory for {} '{}': {}", context, Util::PathHelpers::ToUtf8(path), ec.message());
					return false;
				}
			}

			// Process and thread qualified so concurrent writers cannot collide on the temporary.
			auto temporaryPath = path;
			temporaryPath += std::format(".{}.{}.tmp", ::GetCurrentProcessId(), ::GetCurrentThreadId());
			if (!WriteRawContent(temporaryPath, content)) {
				L->error("Could not write temporary {} file '{}'", context, Util::PathHelpers::ToUtf8(temporaryPath));
				std::filesystem::remove(temporaryPath, ec);
				return false;
			}

			if (::MoveFileExW(temporaryPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
				return true;
			}

			const auto moveError = ::GetLastError();
			// Virtual filesystems can reject the replace while still allowing a direct write.
			const bool wroteDirectly = WriteRawContent(path, content);
			std::filesystem::remove(temporaryPath, ec);
			if (wroteDirectly) {
				L->warn("Replaced {} '{}' by direct write (Win32 error {})", context, Util::PathHelpers::ToUtf8(path), moveError);
				return true;
			}
			L->error("Could not replace {} '{}' (Win32 error {})", context, Util::PathHelpers::ToUtf8(path), moveError);
			return false;
		}

		namespace
		{
			/** @brief Logs why a JSON file was rejected and hands the reason to the caller when requested. */
			void ReportReadFailure(const std::filesystem::path& path, std::string_view context, std::string reason, std::string* error)
			{
				L->warn("Could not read {} '{}': {}", context, Util::PathHelpers::ToUtf8(path), reason);
				if (error)
					*error = std::move(reason);
			}
		}

		template <class Json>
		std::optional<Json> ReadJsonFile(const std::filesystem::path& path, std::string_view context, std::uintmax_t maxBytes, std::string* error)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file.is_open())
				return std::nullopt;
			try {
				if (!maxBytes)
					return Json::parse(file);
				// One byte past the limit proves it was exceeded, and the parse sees only the bytes measured.
				std::string text(maxBytes + 1, '\0');
				file.read(text.data(), static_cast<std::streamsize>(text.size()));
				text.resize(static_cast<size_t>(file.gcount()));
				if (file.bad() || (file.fail() && !file.eof())) {
					ReportReadFailure(path, context, "failed to read the open file", error);
					return std::nullopt;
				}
				if (text.size() > maxBytes) {
					ReportReadFailure(path, context, std::format("exceeds the {} byte limit", maxBytes), error);
					return std::nullopt;
				}
				return Json::parse(text);
			} catch (const std::exception& e) {
				ReportReadFailure(path, context, e.what(), error);
				return std::nullopt;
			}
		}

		template std::optional<nlohmann::json> ReadJsonFile<nlohmann::json>(const std::filesystem::path&, std::string_view, std::uintmax_t, std::string*);
		template std::optional<nlohmann::ordered_json> ReadJsonFile<nlohmann::ordered_json>(const std::filesystem::path&, std::string_view, std::uintmax_t, std::string*);
	}
}
