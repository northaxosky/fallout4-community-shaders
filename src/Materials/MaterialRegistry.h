#pragma once

#include "Utils/StringCompare.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cs::materials
{
	// 0 is no record; ids are never reused in a session.
	using RecordId = std::uint16_t;

	// Baked draw data may hold the id, so records are never freed.
	template <class Material>
	struct MaterialRecord
	{
		RecordId id;
		std::string name;
		Material material;
	};

	enum class IngestOutcome : std::uint8_t
	{
		kPublished,
		kReused,
		kChangedOnDisk  // differs from the kept record
	};

	// Named materials under consecutive ids, inside one owner's id range.
	template <class Material>
	class MaterialRegistry
	{
	public:
		using Record = MaterialRecord<Material>;

		struct Published
		{
			const Record* record = nullptr;  // null when the range is full
			IngestOutcome outcome = IngestOutcome::kPublished;
		};

		MaterialRegistry(RecordId a_first, RecordId a_last) :
			_first(a_first), _capacity(static_cast<std::size_t>(a_last - a_first) + 1),
			_slots(std::make_unique<std::atomic<const Record*>[]>(_capacity))
		{}

		// Keeps the first material of a name.
		[[nodiscard]] Published Publish(std::string_view a_name, Material a_material)
		{
			const auto key = util::ToLowerAscii(a_name);
			std::unique_lock lock(_lock);
			if (const auto found = _byName.find(key); found != _byName.end())
				return { found->second, found->second->material == a_material ? IngestOutcome::kReused : IngestOutcome::kChangedOnDisk };
			const auto index = Count();
			if (index >= _capacity)
				return {};
			const auto* record = Store({ static_cast<RecordId>(_first + index), key, std::move(a_material) });
			_count.store(index + 1, std::memory_order_release);
			return { record };
		}

		// Publishes a saved edit under a_id; earlier pointers stay valid.
		void Replace(RecordId a_id, Material a_material)
		{
			std::unique_lock lock(_lock);
			if (const auto* record = Get(a_id))
				Store({ a_id, record->name, std::move(a_material) });
		}

		[[nodiscard]] const Record* Find(std::string_view a_name) const
		{
			std::shared_lock lock(_lock);
			const auto found = _byName.find(util::ToLowerAscii(a_name));
			return found == _byName.end() ? nullptr : found->second;
		}

		// Lock-free; null for 0, another owner's ids and unpublished ids.
		[[nodiscard]] const Record* Get(RecordId a_id) const noexcept
		{
			if (a_id < _first || a_id - _first >= Count())
				return nullptr;
			return _slots[a_id - _first].load(std::memory_order_acquire);
		}

		[[nodiscard]] RecordId First() const noexcept { return _first; }
		[[nodiscard]] std::size_t Count() const noexcept { return _count.load(std::memory_order_acquire); }

	private:
		const Record* Store(Record a_record)
		{
			const auto* record = _owned.emplace_back(std::make_unique<const Record>(std::move(a_record))).get();
			_byName[record->name] = record;
			_slots[record->id - _first].store(record, std::memory_order_release);
			return record;
		}

		const RecordId _first;
		const std::size_t _capacity;
		std::unique_ptr<std::atomic<const Record*>[]> _slots;
		std::atomic<std::size_t> _count{ 0 };
		mutable std::shared_mutex _lock;
		std::unordered_map<std::string, const Record*> _byName;
		std::vector<std::unique_ptr<const Record>> _owned;
	};
}
