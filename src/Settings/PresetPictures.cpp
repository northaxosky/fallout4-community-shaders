#include "Settings/PresetPictures.h"

#include "Utils/PathUtf8.h"
#include "Utils/StringCompare.h"

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

namespace cs
{
	namespace
	{
		settings::StringList GetNames(const PresetManifest& a_manifest, std::size_t a_kind)
		{
			if (a_kind == kScreenshots)
				return a_manifest.screenshots;
			const auto& name = a_kind == kLogo ? a_manifest.logo : a_manifest.cover;
			return name.empty() ? settings::StringList{} : settings::StringList{ name };
		}

		void SetNames(PresetManifest& a_manifest, std::size_t a_kind, settings::StringList a_names)
		{
			if (a_kind == kScreenshots)
				a_manifest.screenshots = std::move(a_names);
			else
				(a_kind == kLogo ? a_manifest.logo : a_manifest.cover) = a_names.empty() ? std::string{} : std::move(a_names.front());
		}

		std::string Extension(const std::filesystem::path& a_file)
		{
			return util::ToLowerAscii(util::PathToUtf8(a_file.extension()));
		}

		bool IsPicture(const std::filesystem::path& a_file)
		{
			return std::ranges::contains(kPictureExtensions, Extension(a_file));
		}

		bool StaysInFolder(const std::filesystem::path& a_name)
		{
			return !a_name.has_root_path() && !std::ranges::contains(a_name, std::filesystem::path(".."));
		}
	}

	std::filesystem::path PictureFolder(const std::filesystem::path& a_preset)
	{
		return a_preset.parent_path() / a_preset.stem();
	}

	PictureFiles FindPictures(const std::filesystem::path& a_preset, const PresetManifest& a_manifest)
	{
		std::error_code ec;
		const auto folder = std::filesystem::absolute(PictureFolder(a_preset), ec);
		PictureFiles files;
		for (std::size_t kind = 0; kind < files.size(); ++kind) {
			for (const auto& name : GetNames(a_manifest, kind))
				files[kind].push_back((folder / util::PathFromUtf8(name)).lexically_normal());
		}
		return files;
	}

	void CheckPictures(PresetManifest& a_manifest, std::vector<std::string>& a_warnings)
	{
		for (std::size_t kind = 0; kind < kPictureSlots.size(); ++kind) {
			auto names = GetNames(a_manifest, kind);
			std::erase_if(names, [&](const std::string& a_name) {
				const auto file = util::PathFromUtf8(a_name);
				const bool inside = StaysInFolder(file);
				if (inside && IsPicture(file))
					return false;
				a_warnings.push_back(std::format("meta.{}: '{}' {}; ignoring", kPictureSlots[kind].key, a_name,
					inside ? "is not a picture type that can be shown" : "is not in the preset's folder"));
				return true;
			});
			SetNames(a_manifest, kind, std::move(names));
		}
	}

	bool SavePictures(const std::filesystem::path& a_preset, const PictureFiles& a_files, PresetManifest& a_manifest, std::string& a_err)
	{
		const auto folder = PictureFolder(a_preset);
		// A source can be another picture's old file, so all are copied first.
		std::vector<std::pair<std::filesystem::path, std::filesystem::path>> copies;
		const auto fail = [&](const std::filesystem::path& a_file, std::string_view a_reason) {
			std::error_code ignored;
			for (const auto& copy : copies)
				std::filesystem::remove(copy.first, ignored);
			a_err = std::format("Could not save the picture {}: {}", util::PathToUtf8(a_file), a_reason);
			return false;
		};
		std::error_code ec;
		for (std::size_t kind = 0; kind < a_files.size(); ++kind) {
			const auto& slot = kPictureSlots[kind];
			settings::StringList names;
			for (const auto& source : a_files[kind]) {
				if (!IsPicture(source))
					return fail(source, "this type cannot be shown");
				const auto number = slot.several ? std::to_string(names.size() + 1) : std::string{};
				const auto target = folder / util::PathFromUtf8(names.emplace_back(std::format("{}{}{}", slot.stem, number, Extension(source))));
				if (std::filesystem::equivalent(source, target, ec))
					continue;
				std::filesystem::create_directories(folder, ec);
				auto temporary = target;
				temporary += L".tmp";
				copies.emplace_back(temporary, target);
				if (!std::filesystem::copy_file(source, temporary, std::filesystem::copy_options::overwrite_existing, ec))
					return fail(source, ec.message());
				// A copied read-only flag would block the next export.
				std::filesystem::permissions(temporary, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ec);
			}
			SetNames(a_manifest, kind, std::move(names));
		}
		for (const auto& [temporary, target] : copies) {
			std::filesystem::rename(temporary, target, ec);
			if (ec)
				return fail(target, ec.message());
		}
		return true;
	}

	std::vector<std::filesystem::path> RemovePictures(const std::filesystem::path& a_preset, const PresetManifest& a_old, const PresetManifest& a_kept)
	{
		std::vector<std::filesystem::path> kept, left;
		for (auto& files : FindPictures(a_preset, a_kept))
			kept.append_range(files);
		std::error_code ec;
		const auto top = std::filesystem::absolute(PictureFolder(a_preset), ec).lexically_normal();
		for (const auto& files : FindPictures(a_preset, a_old)) {
			for (const auto& file : files) {
				if (std::ranges::any_of(kept, [&](const auto& a_other) { return std::filesystem::equivalent(file, a_other, ec); }))
					continue;
				std::filesystem::remove(file, ec);
				if (ec)
					left.push_back(file);
				for (auto folder = file.parent_path(); std::filesystem::is_empty(folder, ec) && !ec; folder = folder.parent_path()) {
					std::filesystem::remove(folder, ec);
					if (ec || folder == top)
						break;
				}
			}
		}
		return left;
	}
}
