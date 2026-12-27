#include "MaterialTags.h"

#include <algorithm>
#include <map>
#include <ranges>

namespace cs::features::true_pbr
{
	engine::PrepassRecord MaterialTags::Lookup(const void* a_material) const
	{
		if (Count() == 0)
			return {};
		std::shared_lock lock(_lock);
		const auto found = _tags.find(a_material);
		if (found == _tags.end())
			return {};
		engine::PrepassRecord record;
		for (std::size_t layer = 0; layer < engine::kPrepassRecordLayers; ++layer) {
			const auto& source = found->second.layers[layer];
			if (source.id == 0)
				continue;
			record.layers[layer].id = source.id;
			std::ranges::transform(source.textures, record.layers[layer].textures.begin(), [](const auto& a_texture) { return a_texture.get(); });
		}
		return record;
	}

	MaterialTags::Entry MaterialTags::Replace(const void* a_material, Entry&& a_entry, bool a_countConflict)
	{
		Entry displaced;
		const auto found = _tags.find(a_material);
		if (found != _tags.end()) {
			const auto differs = [&](std::size_t a_layer) { return found->second.layers[a_layer].id != a_entry.layers[a_layer].id; };
			if (a_countConflict && std::ranges::any_of(std::views::iota(std::size_t{ 0 }, engine::kPrepassRecordLayers), differs))
				_conflicts.fetch_add(1, std::memory_order_relaxed);
			displaced = std::exchange(found->second, std::move(a_entry));
			if (!found->second.Tagged())
				_tags.erase(found);
		} else if (a_entry.Tagged()) {
			_tags.emplace(a_material, std::move(a_entry));
		}
		_count.store(_tags.size(), std::memory_order_release);
		return displaced;
	}

	MaterialTags::Layer MaterialTags::ReplaceLayer(const void* a_material, std::size_t a_layer, Layer&& a_value)
	{
		const auto found = _tags.find(a_material);
		if (found == _tags.end()) {
			if (a_value.id != 0) {
				Entry entry;
				entry.layers[a_layer] = std::move(a_value);
				_tags.emplace(a_material, std::move(entry));
			}
		} else {
			auto& layer = found->second.layers[a_layer];
			if (layer.id != 0 && layer.id != a_value.id)
				_conflicts.fetch_add(1, std::memory_order_relaxed);
			a_value = std::exchange(layer, std::move(a_value));
			if (!found->second.Tagged())
				_tags.erase(found);
		}
		_count.store(_tags.size(), std::memory_order_release);
		return std::move(a_value);
	}

	void MaterialTags::Assign(const void* a_material, RecordId a_id, RecordTextureSet a_textures)
	{
		AssignLayer(a_material, 0, a_id, std::move(a_textures));
	}

	void MaterialTags::AssignLayer(const void* a_material, std::size_t a_layer, RecordId a_id, RecordTextureSet a_textures)
	{
		if (a_layer >= engine::kPrepassRecordLayers)
			return;
		Layer displaced;
		std::unique_lock lock(_lock);
		displaced = ReplaceLayer(a_material, a_layer, Layer{ a_id, std::move(a_textures) });
	}

	void MaterialTags::Inherit(const void* a_dest, const void* a_source)
	{
		Entry displaced;
		std::unique_lock lock(_lock);
		const auto source = _tags.find(a_source);
		auto entry = source != _tags.end() ? source->second : Entry{};
		displaced = Replace(a_dest, std::move(entry), source != _tags.end());
	}

	void MaterialTags::Erase(const void* a_material)
	{
		if (Count() == 0)
			return;
		Entry displaced;
		std::unique_lock lock(_lock);
		displaced = Replace(a_material, {}, false);
	}

	std::vector<std::pair<RecordId, std::size_t>> MaterialTags::LiveByRecord() const
	{
		std::map<RecordId, std::size_t> perRecord;
		{
			std::shared_lock lock(_lock);
			for (const auto& entry : _tags) {
				for (const auto& layer : entry.second.layers) {
					if (layer.id != 0)
						++perRecord[layer.id];
				}
			}
		}
		return { perRecord.begin(), perRecord.end() };
	}

	MaterialTags& Tags()
	{
		static MaterialTags tags;
		return tags;
	}
}
