#include "Menu/TexturePicker.h"

#include "Host/HostClient.h"
#include "Render/Engine.h"
#include "Utils/DirectoryScan.h"
#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"
#include "Utils/TextureReadback.h"

#include "RE/B/BSShaderManager.h"

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

namespace cs::ui
{
	namespace
	{
		constexpr std::string_view kRoot = "textures";
		constexpr float kPreviewUnits = 16.0f;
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
		dmui::Image MakeImage(ID3D11ShaderResourceView* a_view)
		{
			auto* context = engine::GetImmediateContext();
			D3D11_TEXTURE2D_DESC desc{};
			const auto copy = util::CopyTextureOut(engine::GetDevice(), context, a_view, kPreviewTexels, desc);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (!copy || FAILED(context->Map(copy.get(), 0, D3D11_MAP_READ, 0, &mapped)))
				return {};
			const auto pixels = util::DecodeRgba8({ desc.Width, desc.Height, desc.Format, mapped.RowPitch, mapped.DepthPitch, static_cast<std::uint8_t*>(mapped.pData) });
			context->Unmap(copy.get(), 0);
			const auto* image = pixels.GetImage(0, 0, 0);
			if (!image)
				return {};
			for (std::size_t alpha = 3; alpha < pixels.GetPixelsSize(); alpha += 4)
				pixels.GetPixels()[alpha] = 0xFF;
			return host::HostClient::Get().Client().CreateImage({ .width = desc.Width, .height = desc.Height, .data = image->pixels, .byteCount = image->slicePitch, .rowPitch = image->rowPitch });
		}
	}

	Edit TexturePicker::DrawPath(const std::string& a_id, std::string& a_path)
	{
		const Id scope{ a_id };
		const Layout row{ "path", { Fill(), Fit() } };
		if (!row)
			return {};
		Edit result;
		row.Next();
		auto& text = _texts[a_id];
		if (_typing != a_id && text.Text() != a_path)
			text.Replace(a_path);
		const auto edit = TextInput("text", text, { .hint = "None" });
		if (edit.active)
			_typing = a_id;
		else if (_typing == a_id)
			_typing.clear();
		if (edit.completed && text.Text() != a_path) {
			a_path = text.Text();
			result = { true, true };
		}
		if (!a_path.empty() && IsHovered())
			DrawPreview(a_path);
		row.Next();
		if (Button({ .label = "Browse" })) {
			_owner = a_id;
			Enter(FolderOf(a_path));
		}
		if (_owner != a_id)
			return result;
		bool open = true;
		if (const Popup popup{ "list", open }; popup) {
			if (auto picked = DrawList()) {
				a_path = *std::move(picked);
				result = { true, true };
				open = false;
			}
		}
		if (!open)
			_owner.clear();
		return result;
	}

	void TexturePicker::Enter(std::string a_folder)
	{
		_folder = std::move(a_folder);
		_search.Replace({});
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

	std::optional<std::string> TexturePicker::DrawList()
	{
		Text(std::format("Data\\{}", _folder), { .tone = Tone::kDisabled });
		if (const Layout bar{ "bar", { Fit(), Fill() } }; bar) {
			bar.Next();
			if (Button({ .label = "Up", .enabled = _folder != kRoot }))
				Enter(Parent(_folder));
			bar.Next();
			TextInput("search", _search, { .hint = "Search this folder", .style = TextInputStyle::kSearch });
		}

		std::vector<std::pair<const std::string*, bool>> rows;
		for (const auto* names : { &_folders, &_files }) {
			for (const auto& name : *names) {
				if (util::ContainsIgnoreCase(name, _search.Text()))
					rows.emplace_back(&name, names == &_folders);
			}
		}
		// Entering a folder replaces the names the rows point to.
		std::optional<std::string> entered, picked;
		if (const Table table{ "files", { .rowCount = rows.size(), .heightUnits = 20.0f, .noHeader = true, .columns = { { .cell = Units(32.0f) } } } }; table) {
			for (const auto i : table.Rows()) {
				table.Next();
				const auto& [name, folder] = rows[i];
				const auto path = std::format("{}\\{}", _folder, *name);
				if (Selectable(folder ? *name + '\\' : *name))
					(folder ? entered : picked) = path;
				if (!folder && IsHovered())
					DrawPreview(path);
			}
		}
		Text("Files inside archives are not listed. Type their path instead.", { .tone = Tone::kDisabled });
		if (entered)
			Enter(*std::move(entered));
		return picked;
	}

	void TexturePicker::DrawPreview(const std::string& a_path)
	{
		if (_preview.path != a_path) {
			_preview = { .path = a_path, .texture = engine::LoadGameTexture(a_path, false) };
		}
		if (_preview.texture && !_preview.image) {
			const auto* renderer = _preview.texture->rendererTexture;
			// The view can arrive some frames after the texture.
			if (auto* view = renderer ? renderer->srView : nullptr) {
				_preview.image = MakeImage(reinterpret_cast<ID3D11ShaderResourceView*>(view));
				if (!_preview.image)
					_preview.texture = nullptr;
			}
		}
		const Tooltip tooltip{};
		if (!tooltip)
			return;
		Text(a_path);
		if (_preview.image)
			static_cast<void>(Image(_preview.image, { .heightUnits = kPreviewUnits }));
		else
			Text(_preview.texture ? "Loading" : "This texture cannot be shown.", { .tone = Tone::kDisabled });
	}
}
