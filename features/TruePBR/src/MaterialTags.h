#pragma once

#include "MaterialRegistry.h"
#include "RecordTextures.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <shared_mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cs::features::true_pbr
{
	class MaterialTags
	{
	public:
		// Lock-free while nothing is tagged. The textures stay valid while the material lives.
		[[nodiscard]] engine::PrepassRecord Lookup(const void* a_material) const;

		// Objects use layer 0; a different tag there is a shared material, counted.
		void Assign(const void* a_material, RecordId a_id, RecordTextureSet a_textures = {});

		// The entry stays while any layer keeps a nonzero id.
		void AssignLayer(const void* a_material, std::size_t a_layer, RecordId a_id, RecordTextureSet a_textures = {});

		// Copies a_source's tag to a_dest; untags a_dest when none.
		void Inherit(const void* a_dest, const void* a_source);

		void Erase(const void* a_material);

		[[nodiscard]] std::size_t Count() const noexcept { return _count.load(std::memory_order_acquire); }
		[[nodiscard]] std::uint64_t Conflicts() const noexcept { return _conflicts.load(std::memory_order_relaxed); }

		void NoteForeignPath() noexcept { _foreign.fetch_add(1, std::memory_order_relaxed); }
		[[nodiscard]] std::uint64_t ForeignPaths() const noexcept { return _foreign.load(std::memory_order_relaxed); }

		[[nodiscard]] std::vector<std::pair<RecordId, std::size_t>> LiveByRecord() const;

	private:
		struct Layer
		{
			RecordId id = 0;
			RecordTextureSet textures;
		};

		struct Entry
		{
			std::array<Layer, engine::kPrepassRecordLayers> layers;

			[[nodiscard]] bool Tagged() const noexcept
			{
				return std::ranges::any_of(layers, [](const Layer& a_layer) { return a_layer.id != 0; });
			}
		};

		// Under the unique lock; the displaced entry is released after unlocking.
		[[nodiscard]] Entry Replace(const void* a_material, Entry&& a_entry, bool a_countConflict);
		[[nodiscard]] Layer ReplaceLayer(const void* a_material, std::size_t a_layer, Layer&& a_value);

		mutable std::shared_mutex _lock;
		std::unordered_map<const void*, Entry> _tags;
		std::atomic<std::size_t> _count{ 0 };
		std::atomic<std::uint64_t> _conflicts{ 0 };
		std::atomic<std::uint64_t> _foreign{ 0 };
	};

	[[nodiscard]] MaterialTags& Tags();
}
