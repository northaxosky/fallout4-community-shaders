#include "Utils/FileDialog.h"

#include "Log.h"
#include "Render/FrameDispatcher.h"

#include <shobjidl.h>
#include <winrt/base.h>

#include <atomic>
#include <thread>
#include <utility>

namespace cs::util
{
	namespace
	{
		auto* L = log::Get("cs.menu");

		std::atomic_bool open{ false };

		HRESULT ShowDialog(const FileDialogOptions& a_options, std::vector<std::filesystem::path>& a_files)
		{
			winrt::com_ptr<IFileOpenDialog> dialog;
			if (const auto result = CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())); FAILED(result))
				return result;
			const COMDLG_FILTERSPEC type{ a_options.typeName.c_str(), a_options.pattern.c_str() };
			dialog->SetFileTypes(1, &type);
			dialog->SetTitle(a_options.title.c_str());
			FILEOPENDIALOGOPTIONS flags{};
			dialog->GetOptions(&flags);
			// Game files are opened relative to the current directory.
			flags |= FOS_NOCHANGEDIR | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST;
			dialog->SetOptions(a_options.several ? flags | FOS_ALLOWMULTISELECT : flags);
			if (const auto result = dialog->Show(a_options.owner); FAILED(result))
				return result == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? S_OK : result;
			winrt::com_ptr<IShellItemArray> items;
			if (const auto result = dialog->GetResults(items.put()); FAILED(result))
				return result;
			DWORD count = 0;
			items->GetCount(&count);
			for (DWORD i = 0; i < count; ++i) {
				winrt::com_ptr<IShellItem> item;
				PWSTR path = nullptr;
				if (SUCCEEDED(items->GetItemAt(i, item.put())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
					a_files.emplace_back(path);
					CoTaskMemFree(path);
				}
			}
			return S_OK;
		}
	}

	bool IsFileDialogOpen() noexcept { return open.load(std::memory_order_acquire); }

	void PickFiles(FileDialogOptions a_options, std::function<void(std::vector<std::filesystem::path>)> a_done)
	{
		if (open.exchange(true))
			return;
		// Detached, so an open dialog never holds up closing the game.
		std::thread([options = std::move(a_options), done = std::move(a_done)] {
			std::vector<std::filesystem::path> files;
			const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
			const auto result = SUCCEEDED(com) ? ShowDialog(options, files) : com;
			if (SUCCEEDED(com))
				CoUninitialize();
			if (FAILED(result))
				L->warn("The file dialog failed ({:08X})", static_cast<std::uint32_t>(result));
			if (!files.empty())
				render::PostToFrame([done, files = std::move(files)] { done(files); });
			open.store(false, std::memory_order_release);
		}).detach();
	}
}
