#pragma once

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace cs::util
{
	struct FileVersion
	{
		std::uint16_t major = 0;
		std::uint16_t minor = 0;
		std::uint16_t build = 0;
		std::uint16_t revision = 0;

		[[nodiscard]] std::string ToString() const
		{
			return std::format("{}.{}.{}.{}", major, minor, build, revision);
		}
	};

	[[nodiscard]] inline std::optional<FileVersion> ReadFileVersion(const std::filesystem::path& a_path)
	{
		DWORD ignored = 0;
		const DWORD size = GetFileVersionInfoSizeW(a_path.c_str(), &ignored);
		if (size == 0)
			return std::nullopt;

		std::vector<std::byte> bytes(size);
		if (!GetFileVersionInfoW(a_path.c_str(), 0, size, bytes.data()))
			return std::nullopt;

		void* value = nullptr;
		UINT valueSize = 0;
		if (!VerQueryValueW(bytes.data(), L"\\", &value, &valueSize) || !value || valueSize < sizeof(VS_FIXEDFILEINFO))
			return std::nullopt;

		const auto& fixed = *static_cast<const VS_FIXEDFILEINFO*>(value);
		if (fixed.dwSignature != 0xFEEF04BD)
			return std::nullopt;

		DWORD versionMs = fixed.dwFileVersionMS;
		DWORD versionLs = fixed.dwFileVersionLS;
		const bool manifestShimmed =
			HIWORD(versionMs) == 6 && LOWORD(versionMs) <= 3 && HIWORD(fixed.dwProductVersionMS) >= 10 && versionLs == fixed.dwProductVersionLS;
		// System DLL file versions may be manifest-shimmed.
		if (manifestShimmed) {
			versionMs = fixed.dwProductVersionMS;
			versionLs = fixed.dwProductVersionLS;
		}
		return FileVersion{ HIWORD(versionMs), LOWORD(versionMs), HIWORD(versionLs), LOWORD(versionLs) };
	}
}
