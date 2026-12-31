#include "Menu/TexturePicker.h"

#include "Menu/SettingWidgets.h"
#include "Render/Engine.h"
#include "Utils/DirectoryScan.h"
#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"
#include "Utils/TextureReadback.h"

#include "RE/B/BSShaderManager.h"

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

namespace cs::ui
{
	namespace
	{
		constexpr const char* kPopup = "texture-picker";
		constexpr std::string_view kRoot = "textures";
		// In lines of text, and in texels.
		constexpr float kPreviewSize = 16.0f;
		constexpr std::uint32_t kPreviewTexels = 512;

		// Relative, so a mod manager's virtual Data folder is the one listed.
		std::filesystem::path OnDisk(const std::string& a_folder)
		{
			return std::filesystem::path("Data") / util::PathFromUtf8(a_folder);
		}

		std::string Parent(const std::string& a_path)
		{
			const auto split = a_path.rfind('\\');
			return split == std::string::npos ? std::string(kRoot) : a_path.substr(0, split);
		}

		// The nearest loose folder; the file itself can be in an archive.
		std::string FolderOf(const std::string& a_path)
		{
			auto folder = util::ToLowerAscii(a_path);
			std::ranges::replace(folder, '/', '\\');
			if (!folder.starts_with(std::string(kRoot) + '\\'))
				return std::string(kRoot);
			std::error_code ec;
			do
				folder = Parent(folder);
			while (folder != kRoot && !std::filesystem::is_directory(OnDisk(folder), ec));
			return folder;
		}

		// The menu host takes no compressed texture, and alpha would hide the color.
		std::optional<dmui::ImageResource> MakeImage(ID3D11ShaderResourceView* a_view)
		{
			auto* context = engine::GetImmediateContext();
			D3D11_TEXTURE2D_DESC desc{};
			const auto copy = util::CopyTextureOut(engine::GetDevice(), context, a_view, kPreviewTexels, desc);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (!copy || FAILED(context->Map(copy.get(), 0, D3D11_MAP_READ, 0, &mapped)))
				return std::nullopt;
			const auto pixels = util::DecodeRgba8({ desc.Width, desc.Height, desc.Format, mapped.RowPitch, mapped.DepthPitch, static_cast<std::uint8_t*>(mapped.pData) });
			context->Unmap(copy.get(), 0);
			const auto* image = pixels.GetImage(0, 0, 0);
			if (!image)
				return std::nullopt;
			for (std::size_t alpha = 3; alpha < pixels.GetPixelsSize(); alpha += 4)
				pixels.GetPixels()[alpha] = 0xFF;
			return host::HostClient::Get().Client().CreateImage({ .width = desc.Width, .height = desc.Height, .pixelFormat = DMUI_PIXEL_FORMAT_RGBA8_UNORM, .rowPitch = image->rowPitch, .accessibleByteCount = image->slicePitch, .pixels = image->pixels });
		}
	}

	EditResult TexturePicker::DrawPath(const std::string& a_label, std::string& a_path)
	{
		EditResult result;
		// The frame height covers the button's padding and the gap.
		dmui::ui::SetNextItemWidth(dmui::ui::GetContentRegionAvail().x - dmui::ui::CalcTextSize("Browse").x - dmui::ui::GetFrameHeight());
		char buffer[1024]{};
		(_typing == a_label ? _text : a_path).copy(buffer, sizeof(buffer) - 1);
		if (dmui::ui::InputTextWithHint(a_label.c_str(), "None", buffer, sizeof(buffer))) {
			_typing = a_label;
			_text = buffer;
		}
		if (dmui::ui::IsItemDeactivatedAfterEdit() && _typing == a_label) {
			_typing.clear();
			result.changed = result.completed = a_path != _text;
			a_path = std::exchange(_text, {});
		}
		if (!a_path.empty() && dmui::ui::IsItemHovered(dmui::ui::HoveredFlags::kForTooltip))
			DrawPreview(a_path);
		dmui::ui::SameLine();
		if (dmui::ui::Button(("Browse" + a_label).c_str())) {
			_owner = a_label;
			_opening = true;
			Enter(FolderOf(a_path));
		}
		if (_picked && _owner == a_label) {
			a_path = *std::exchange(_picked, std::nullopt);
			result.changed = result.completed = true;
		}
		return result;
	}

	void TexturePicker::Enter(std::string a_folder)
	{
		_folder = std::move(a_folder);
		_search.clear();
		_folders.clear();
		_files.clear();
		std::error_code ec;
		util::ForEachDirectoryEntry(OnDisk(_folder), ec, [&](const std::filesystem::directory_entry& a_entry) {
			std::error_code ignored;
			auto name = util::ToLowerAscii(util::PathToUtf8(a_entry.path().filename()));
			if (a_entry.is_directory(ignored))
				_folders.push_back(std::move(name));
			else if (name.ends_with(".dds"))
				_files.push_back(std::move(name));
		});
		std::ranges::sort(_folders);
		std::ranges::sort(_files);
	}

	void TexturePicker::DrawList()
	{
		if (std::exchange(_opening, false))
			dmui::ui::OpenPopup(kPopup);
		const dmui::ui::PopupScope popup{ kPopup };
		if (!popup)
			return;
		dmui::ui::TextDisabled("Data\\%s", _folder.c_str());
		{
			const dmui::DisabledScope disabled{ _folder == kRoot };
			if (dmui::ui::Button("Up"))
				Enter(Parent(_folder));
		}
		dmui::ui::SameLine();
		static_cast<void>(host::HostClient::Get().Client().DrawSearchInput("##texture-picker-search", "Search this folder", _search));

		std::vector<std::pair<const std::string*, bool>> rows;
		for (const auto* names : { &_folders, &_files }) {
			for (const auto& name : *names) {
				if (dmui::ContainsFolded(name, _search))
					rows.emplace_back(&name, names == &_folders);
			}
		}
		// Entering a folder replaces the names the rows point to.
		std::optional<std::string> entered;
		const float font = dmui::ui::GetFontSize();
		if (dmui::ui::BeginTable("texture-picker-files", 1, dmui::ui::TableFlags::kScrollY | dmui::ui::TableFlags::kRowBg, { font * 32.0f, font * 20.0f })) {
			dmui::ui::ListClipper clipper;
			clipper.Begin(static_cast<int>(rows.size()), dmui::ui::GetTextLineHeightWithSpacing());
			while (clipper.Step()) {
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
					const auto& [name, folder] = rows[static_cast<std::size_t>(i)];
					const auto path = std::format("{}\\{}", _folder, *name);
					dmui::ui::TableNextRow();
					static_cast<void>(dmui::ui::TableNextColumn());
					if (folder) {
						if (dmui::ui::Selectable((*name + '\\').c_str(), false, dmui::ui::SelectableFlags::kSpanAllColumns))
							entered = path;
						continue;
					}
					if (dmui::ui::Selectable(name->c_str(), false, dmui::ui::SelectableFlags::kSpanAllColumns))
						_picked = path;
					if (dmui::ui::IsItemHovered(dmui::ui::HoveredFlags::kForTooltip))
						DrawPreview(path);
				}
			}
			clipper.End();
			dmui::ui::EndTable();
		}
		dmui::ui::TextDisabled("Files inside archives are not listed. Type their path instead.");
		if (entered)
			Enter(*std::move(entered));
		// A pick inside the table's scroll area does not close the popup itself.
		if (_picked)
			dmui::ui::CloseCurrentPopup();
	}

	void TexturePicker::DrawPreview(const std::string& a_path)
	{
		if (_preview.path != a_path) {
			_preview = { .path = a_path, .texture = engine::LoadGameTexture(a_path, false) };
		}
		if (_preview.texture && !_preview.image.Handle()) {
			const auto* renderer = _preview.texture->rendererTexture;
			// The view can arrive some frames after the texture.
			if (auto* view = renderer ? renderer->srView : nullptr) {
				if (auto image = MakeImage(reinterpret_cast<ID3D11ShaderResourceView*>(view)))
					_preview.image = std::move(*image);
				else
					_preview.texture = nullptr;
			}
		}
		if (!dmui::ui::BeginTooltip())
			return;
		dmui::ui::TextUnformatted(a_path.c_str());
		const float size = dmui::ui::GetFontSize() * kPreviewSize;
		if (_preview.image.Handle())
			static_cast<void>(dmui::ui::Image(_preview.image.Handle(), dmui::ui::Vec2{ size, size }));
		else
			dmui::ui::TextDisabled("%s", _preview.texture ? "Loading" : "This texture cannot be shown.");
		dmui::ui::EndTooltip();
	}
}
