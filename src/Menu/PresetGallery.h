#pragma once

#include "Settings/PresetPictures.h"

#include <DearModdingUI/Client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cs
{
	// Loads and draws one preset's pictures; another preset releases them.
	class PresetGallery
	{
	public:
		// a_revision is PresetManager::Revision(), so changed files load again.
		void Draw(const Preset& a_preset, std::uint32_t a_revision);
		void Release() noexcept;

	private:
		struct Picture
		{
			std::filesystem::path file;
			dmui::Image image;
			// Zero until it can be drawn.
			dmui::ui::Vec2 size{};
			bool failed = false;
		};

		static void Load(Picture& a_picture);
		// Rows of pictures; the index of the one clicked, if any.
		static std::optional<std::size_t> DrawPictures(const char* a_id, std::vector<const Picture*> a_pictures, const char* a_tooltip = nullptr);

		std::string _identity;
		std::uint32_t _revision{};
		std::array<std::vector<Picture>, kPictureKinds> _pictures;
		// The screenshot shown at the page's width.
		const Picture* _opened{};
	};
}
