#pragma once

#include <Windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace cs::util
{
	struct FileDialogOptions
	{
		// Takes no input while the dialog is open.
		HWND owner{};
		std::wstring title;
		// Such as L"Pictures" and L"*.png;*.jpg".
		std::wstring typeName;
		std::wstring pattern;
		bool several = false;
	};

	// One dialog at a time; a second call does nothing while one is open.
	[[nodiscard]] bool IsFileDialogOpen() noexcept;

	// Returns at once. a_done gets the picked files at a later frame boundary.
	void PickFiles(FileDialogOptions a_options, std::function<void(std::vector<std::filesystem::path>)> a_done);
}
