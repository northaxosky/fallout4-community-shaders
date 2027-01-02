#include "Utils/ShaderCache/CacheStorage.h"

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <iterator>
#include <limits>
#include <string_view>
#include <system_error>

#include "Utils/ModuleInfo.h"

namespace cs::shader_cache
{
	namespace
	{
		constexpr std::string_view kIdentitySchema =
			"FO4CS.compiler-identity.v1";
		constexpr std::uint64_t kMaxIdentityBytes = 256ull * 1024ull;
		constexpr std::array kStages{
			ShaderCacheStage::kVertex,
			ShaderCacheStage::kPixel,
			ShaderCacheStage::kCompute
		};

		class ScopedHandle
		{
		public:
			explicit ScopedHandle(HANDLE a_handle) noexcept :
				_handle(a_handle)
			{}

			~ScopedHandle()
			{
				if (_handle != INVALID_HANDLE_VALUE)
					CloseHandle(_handle);
			}

			ScopedHandle(const ScopedHandle&) = delete;
			ScopedHandle& operator=(const ScopedHandle&) = delete;

			[[nodiscard]] HANDLE Get() const noexcept { return _handle; }
			[[nodiscard]] bool Valid() const noexcept
			{
				return _handle != INVALID_HANDLE_VALUE;
			}

		private:
			HANDLE _handle;
		};

		std::string FormatWin32Error(const char* a_stage, DWORD a_error)
		{
			char buffer[128]{};
			std::snprintf(
				buffer,
				std::size(buffer),
				"%s failed (%lu)",
				a_stage,
				a_error);
			return buffer;
		}

		bool WriteAll(HANDLE a_file, std::span<const std::uint8_t> a_bytes) noexcept
		{
			std::size_t written = 0;
			while (written < a_bytes.size()) {
				const auto remaining = a_bytes.size() - written;
				const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(
					remaining,
					std::numeric_limits<DWORD>::max()));
				DWORD produced = 0;
				if (!WriteFile(a_file, a_bytes.data() + written, chunk, &produced, nullptr))
					return false;
				if (produced == 0)
					return false;
				written += produced;
			}
			return true;
		}

		std::string IdentityMechanismToken(
			CompilerIdentityMechanism a_mechanism)
		{
			switch (a_mechanism) {
			case CompilerIdentityMechanism::kVersionInfo:
				return "version-info";
			case CompilerIdentityMechanism::kContentHash:
				return "content-hash";
			default:
				return {};
			}
		}

		std::string EncodeCompilerIdentityFields(
			const CompilerIdentity& a_identity)
		{
			const auto mechanism =
				IdentityMechanismToken(a_identity.mechanism);
			const auto path = EncodeLocator(a_identity.modulePath);
			if (!a_identity.established || mechanism.empty() || path.empty())
				return {};
			return mechanism + "|" + DescribeCompilerIdentityValue(a_identity) + "|" + std::to_string(a_identity.moduleLength) + "|" + path;
		}

		std::string EncodeCacheIdentity(
			const CompilerIdentity& a_identity,
			std::uint32_t a_recordSchemaVersion)
		{
			const auto compilerFields =
				EncodeCompilerIdentityFields(a_identity);
			if (a_recordSchemaVersion == 0 || compilerFields.empty())
				return {};
			return std::string(kIdentitySchema) + "|record-schema=" + std::to_string(a_recordSchemaVersion) + "|" + compilerFields;
		}

		bool IsVersionValue(std::string_view a_value)
		{
			for (unsigned component = 0; component < 4; ++component) {
				const auto separator = a_value.find('.');
				const auto token = a_value.substr(0, separator);
				if (token.empty())
					return false;
				unsigned value = 0;
				const auto parsed =
					std::from_chars(token.data(), token.data() + token.size(), value);
				if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() || value > std::numeric_limits<std::uint16_t>::max()) {
					return false;
				}
				if (component == 3)
					return separator == std::string_view::npos;
				if (separator == std::string_view::npos)
					return false;
				a_value.remove_prefix(separator + 1);
			}
			return false;
		}

		bool IsHashValue(std::string_view a_value)
		{
			constexpr std::string_view prefix = "sha256:";
			if (!a_value.starts_with(prefix) || a_value.size() != prefix.size() + 64) {
				return false;
			}
			return std::ranges::all_of(
				a_value.substr(prefix.size()),
				[](char a_character) {
					return std::isxdigit(
							   static_cast<unsigned char>(a_character)) != 0;
				});
		}

		struct StoredCacheIdentity
		{
			std::uint32_t recordSchemaVersion = 0;
			std::string compiler;
			std::string compilerFields;
		};

		bool ParseCacheIdentity(
			std::string_view a_text,
			StoredCacheIdentity& a_identity)
		{
			a_identity = {};
			const auto schemaEnd = a_text.find('|');
			if (schemaEnd == std::string_view::npos || a_text.substr(0, schemaEnd) != kIdentitySchema) {
				return false;
			}
			a_text.remove_prefix(schemaEnd + 1);

			const auto recordSchemaEnd = a_text.find('|');
			if (recordSchemaEnd == std::string_view::npos)
				return false;
			const auto recordSchema = a_text.substr(0, recordSchemaEnd);
			constexpr std::string_view prefix = "record-schema=";
			if (!recordSchema.starts_with(prefix))
				return false;
			const auto versionText = recordSchema.substr(prefix.size());
			const auto versionParsed = std::from_chars(
				versionText.data(),
				versionText.data() + versionText.size(),
				a_identity.recordSchemaVersion);
			if (versionParsed.ec != std::errc{} || versionParsed.ptr != versionText.data() + versionText.size() || a_identity.recordSchemaVersion == 0) {
				return false;
			}
			a_text.remove_prefix(recordSchemaEnd + 1);
			a_identity.compilerFields.assign(a_text);

			const auto mechanismEnd = a_text.find('|');
			if (mechanismEnd == std::string_view::npos)
				return false;
			const auto mechanism = a_text.substr(0, mechanismEnd);
			a_text.remove_prefix(mechanismEnd + 1);

			const auto valueEnd = a_text.find('|');
			if (valueEnd == std::string_view::npos)
				return false;
			const auto value = a_text.substr(0, valueEnd);
			a_text.remove_prefix(valueEnd + 1);

			const auto lengthEnd = a_text.find('|');
			if (lengthEnd == std::string_view::npos)
				return false;
			const auto lengthText = a_text.substr(0, lengthEnd);
			a_text.remove_prefix(lengthEnd + 1);

			std::uint64_t length = 0;
			const auto parsed = std::from_chars(
				lengthText.data(),
				lengthText.data() + lengthText.size(),
				length);
			if (parsed.ec != std::errc{} || parsed.ptr != lengthText.data() + lengthText.size() || length == 0 || a_text.empty() || a_text.contains('\r') || a_text.contains('\n')) {
				return false;
			}

			if ((mechanism == "version-info" && !IsVersionValue(value)) || (mechanism == "content-hash" && !IsHashValue(value)) || (mechanism != "version-info" && mechanism != "content-hash")) {
				return false;
			}

			a_identity.compiler.assign(value);
			return true;
		}

		bool CacheRootHasRecords(const std::filesystem::path& a_cacheRoot)
		{
			std::error_code error;
			if (!std::filesystem::exists(a_cacheRoot, error))
				return static_cast<bool>(error);
			if (!std::filesystem::is_directory(a_cacheRoot, error))
				return true;
			for (const auto stage : kStages) {
				if (std::filesystem::exists(
						a_cacheRoot / DescribeStage(stage),
						error)) {
					return true;
				}
				if (error)
					return true;
			}
			return false;
		}
	}

	FileReadStatus ReadFileBytes(
		const std::filesystem::path& a_path,
		std::uint64_t a_maxBytes,
		std::vector<std::uint8_t>& a_bytes) noexcept
	{
		a_bytes.clear();
		try {
			const ScopedHandle file(CreateFileW(
				a_path.c_str(),
				GENERIC_READ,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr,
				OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL,
				nullptr));
			// match FXC fallback: only post-open failures are fatal
			if (!file.Valid())
				return FileReadStatus::kMissing;

			LARGE_INTEGER size{};
			if (!GetFileSizeEx(file.Get(), &size) || size.QuadPart < 0)
				return FileReadStatus::kReadFailed;
			if (static_cast<std::uint64_t>(size.QuadPart) > a_maxBytes)
				return FileReadStatus::kTooLarge;

			a_bytes.resize(static_cast<std::size_t>(size.QuadPart));
			std::size_t read = 0;
			while (read < a_bytes.size()) {
				const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(
					a_bytes.size() - read,
					std::numeric_limits<DWORD>::max()));
				DWORD produced = 0;
				if (!ReadFile(file.Get(), a_bytes.data() + read, chunk, &produced, nullptr) || produced == 0) {
					a_bytes.clear();
					return FileReadStatus::kReadFailed;
				}
				read += produced;
			}
			return FileReadStatus::kOk;
		} catch (...) {
			a_bytes.clear();
			return FileReadStatus::kReadFailed;
		}
	}

	std::filesystem::path DefaultCacheRoot()
	{
		static const std::filesystem::path root = [] {
			if (const auto executable = util::ModulePath(nullptr)) {
				return (executable->parent_path() / L"Data" / L"ShaderCache")
				    .lexically_normal();
			}

			std::error_code error;
			auto fallback = std::filesystem::absolute(
				std::filesystem::path(L"Data") / L"ShaderCache",
				error);
			if (error)
				fallback = std::filesystem::path(L"Data") / L"ShaderCache";
			return fallback.lexically_normal();
		}();
		return root;
	}

	std::uintmax_t ClearCacheRecords(
		const std::filesystem::path& a_cacheRoot,
		std::error_code& a_error)
	{
		a_error.clear();
		std::uintmax_t removed{};
		if (!std::filesystem::exists(a_cacheRoot, a_error))
			return removed;
		for (auto entries = std::filesystem::recursive_directory_iterator(a_cacheRoot, a_error);
			!a_error && entries != std::filesystem::recursive_directory_iterator{};
			entries.increment(a_error)) {
			if (entries->path().extension() == L".fxc" &&
				entries->is_regular_file(a_error)) {
				if (std::filesystem::remove(entries->path(), a_error))
					++removed;
			}
			if (a_error)
				break;
		}
		return removed;
	}

	CacheTrimResult TrimCacheRecords(
		const std::filesystem::path& a_cacheRoot,
		std::uint64_t a_maxBytes) noexcept
	{
		CacheTrimResult result;
		try {
			struct Entry
			{
				std::filesystem::path path;
				std::uint64_t bytes;
				std::filesystem::file_time_type time;
			};
			std::vector<Entry> records;
			std::error_code error;
			for (auto entries = std::filesystem::recursive_directory_iterator(
					 a_cacheRoot, std::filesystem::directory_options::skip_permission_denied, error);
				!error && entries != std::filesystem::recursive_directory_iterator{};
				entries.increment(error)) {
				if (entries->path().extension() != L".fxc")
					continue;
				std::error_code entryError;
				if (!entries->is_regular_file(entryError) || entryError)
					continue;
				const auto bytes = entries->file_size(entryError);
				if (entryError)
					continue;
				const auto time = entries->last_write_time(entryError);
				if (entryError)
					continue;
				records.push_back({ entries->path(), bytes, time });
				++result.records;
				result.bytes += bytes;
			}
			if (result.bytes > a_maxBytes) {
				std::ranges::sort(records, {}, &Entry::time);
				for (const auto& record : records) {
					if (result.bytes <= a_maxBytes)
						break;
					const bool removed = std::filesystem::remove(record.path, error);
					if (error)
						continue;
					result.bytes -= record.bytes;
					--result.records;
					result.trimmed += removed ? 1u : 0u;
				}
			}
		} catch (...) {
		}
		return result;
	}

	CacheIdentitySyncResult SynchronizeCacheIdentity(
		const std::filesystem::path& a_cacheRoot,
		const CompilerIdentity& a_identity,
		std::uint32_t a_recordSchemaVersion) noexcept
	{
		CacheIdentitySyncResult result;
		try {
			const auto currentCompiler =
				DescribeCompilerIdentityValue(a_identity);
			const auto currentCompilerFields =
				EncodeCompilerIdentityFields(a_identity);
			const auto current =
				EncodeCacheIdentity(a_identity, a_recordSchemaVersion);
			if (current.empty()) {
				result.error = "cache identity unavailable";
				return result;
			}

			const auto identityPath =
				a_cacheRoot / kIdentityFileName;
			std::vector<std::uint8_t> bytes;
			const auto readStatus =
				ReadFileBytes(identityPath, kMaxIdentityBytes, bytes);

			bool resetRequired = false;
			bool identityCurrent = false;
			if (readStatus == FileReadStatus::kMissing) {
				result.firstRun = !CacheRootHasRecords(a_cacheRoot);
				resetRequired = !result.firstRun;
				if (resetRequired) {
					result.resetMessage =
						"shader cache reset: identity sidecar missing";
				}
			} else if (readStatus == FileReadStatus::kOk) {
				const std::string stored(bytes.begin(), bytes.end());
				StoredCacheIdentity storedIdentity;
				if (!ParseCacheIdentity(stored, storedIdentity)) {
					resetRequired = true;
					result.resetMessage =
						"shader cache reset: identity sidecar invalid";
				} else {
					const bool schemaChanged =
						storedIdentity.recordSchemaVersion != a_recordSchemaVersion;
					const bool compilerChanged =
						storedIdentity.compilerFields != currentCompilerFields;
					identityCurrent = !schemaChanged && !compilerChanged;
					resetRequired = !identityCurrent;
					if (schemaChanged) {
						result.resetMessage =
							"shader cache reset: record schema " + std::to_string(storedIdentity.recordSchemaVersion) + " -> " + std::to_string(a_recordSchemaVersion);
						if (compilerChanged) {
							result.resetMessage += ", compiler " + storedIdentity.compiler + " -> " + currentCompiler;
						}
					} else if (compilerChanged) {
						result.resetMessage =
							"shader cache reset: compiler " + storedIdentity.compiler + " -> " + currentCompiler;
					}
				}
			} else {
				resetRequired = true;
				result.resetMessage =
					"shader cache reset: identity sidecar unreadable";
			}

			if (resetRequired) {
				std::error_code error;
				std::filesystem::remove_all(a_cacheRoot, error);
				if (error) {
					result.error =
						"cache reset failed: " + error.message();
					return result;
				}
				result.reset = true;
			}

			std::string writeError;
			if (!CreateCacheDirectories(a_cacheRoot, writeError)) {
				result.error = writeError;
				return result;
			}
			if (identityCurrent)
				return result;

			const auto* first =
				reinterpret_cast<const std::uint8_t*>(current.data());
			if (WriteRecord(
					identityPath,
					std::span(first, current.size()),
					writeError) == RecordWriteStatus::kFailed) {
				result.error =
					"identity sidecar write failed: " + writeError;
			}
		} catch (const std::exception& exception) {
			result.error = exception.what();
		} catch (...) {
			result.error = "unexpected cache identity failure";
		}
		return result;
	}

	std::filesystem::path BuildRecordPath(
		const std::filesystem::path& a_cacheRoot,
		ShaderCacheStage a_stage,
		const sha256::Sha256Result& a_logicalDigest)
	{
		const auto digest = sha256::Sha256ToHex(a_logicalDigest);
		return a_cacheRoot / DescribeStage(a_stage) / digest.substr(0, 2) / (digest + ".fxc");
	}

	bool CreateCacheDirectories(
		const std::filesystem::path& a_cacheRoot,
		std::string& a_error) noexcept
	{
		a_error.clear();
		try {
			for (const auto stage : kStages) {
				sha256::Sha256Result prefix{};
				for (unsigned value = 0; value < 256; ++value) {
					prefix.bytes.front() = static_cast<std::uint8_t>(value);
					const auto directory =
						BuildRecordPath(a_cacheRoot, stage, prefix).parent_path();
					std::error_code error;
					std::filesystem::create_directories(directory, error);
					if (error && !std::filesystem::is_directory(directory)) {
						a_error = "create_directories failed: " + error.message();
						return false;
					}
				}
			}
			return true;
		} catch (...) {
			a_error = "unexpected failure while creating cache folders";
			return false;
		}
	}

	// No temp-file rename: MO2's usvfs mishandles it, and torn records fail digest validation.
	// Nor folders: concurrent creation corrupts usvfs, so startup makes them.
	RecordWriteStatus WriteRecord(
		const std::filesystem::path& a_path,
		std::span<const std::uint8_t> a_bytes,
		std::string& a_error) noexcept
	{
		a_error.clear();
		try {
			// exclusive share: concurrent readers and writers treat an in-progress record as absent
			const ScopedHandle file(CreateFileW(
				a_path.c_str(),
				GENERIC_WRITE,
				0,
				nullptr,
				CREATE_ALWAYS,
				FILE_ATTRIBUTE_NORMAL,
				nullptr));
			if (!file.Valid()) {
				const auto error = GetLastError();
				if (error == ERROR_SHARING_VIOLATION)
					return RecordWriteStatus::kConcurrentPublication;
				a_error = FormatWin32Error("CreateFileW", error);
				return RecordWriteStatus::kFailed;
			}
			if (!WriteAll(file.Get(), a_bytes)) {
				a_error = FormatWin32Error("WriteFile", GetLastError());
				return RecordWriteStatus::kFailed;
			}
			return RecordWriteStatus::kWritten;
		} catch (...) {
			a_error = "unexpected failure while writing the record";
			return RecordWriteStatus::kFailed;
		}
	}
}
