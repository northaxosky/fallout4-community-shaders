#pragma once

#include "SkinLibrary.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace RE
{
	class BSGeometry;
	class BSLightingShaderProperty;
}

namespace cs::features::skin
{
	// A skin texture that an actor shows, by its MaterialFileName.
	struct ShownSkin
	{
		RE::TESFormID actor = 0;
		std::string file;

		auto operator<=>(const ShownSkin&) const = default;
	};

	// The material of each skin shape. Draws look it up; the main thread finds it.
	class SkinSurfaces
	{
	public:
		// Any thread. An unknown or changed shape waits for Update and has no record.
		[[nodiscard]] SurfaceMaterial Lookup(RE::BSGeometry& a_geometry, const RE::BSLightingShaderProperty& a_property, bool a_face);
		// Main thread, once per frame.
		void Update(SkinLibrary& a_library);
		// Finds every shape's material again in the next Update.
		void Refresh();
		void Clear();

		// Sorted, each once; shapes of no actor are left out.
		[[nodiscard]] std::vector<ShownSkin> Shown() const;
		[[nodiscard]] std::size_t Count() const;

	private:
		// A shape shows another texture when any of these changes.
		struct Source
		{
			const void* material = nullptr;
			const void* textureSet = nullptr;
			const void* parent = nullptr;
			bool face = false;

			bool operator==(const Source&) const = default;
		};

		struct Entry
		{
			RE::NiPointer<RE::BSGeometry> geometry;
			Source source;
			SurfaceMaterial material;
			ShownSkin shown;
			std::uint32_t resolved = 0;
			std::uint32_t seen = 0;
			bool pending = true;
		};

		mutable std::mutex _mutex;
		std::unordered_map<const RE::BSGeometry*, Entry> _entries;
		std::uint32_t _frame = 0;
	};
}
