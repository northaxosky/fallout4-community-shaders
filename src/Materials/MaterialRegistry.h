#pragma once

#include "Utils/StringCompare.h"

#include <algorithm>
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
		RecordId movedFrom = 0;  // an older id that draws may still hold
	};

	enum class IngestOutcome : std::uint8_t
	{
		kPublished,
		kReused,
		kChangedOnDisk  // differs from the kept record
	};

	// A second id range, used once a_after ids of the main one are taken.
	struct OverflowIds
	{
		RecordId first = 0;
		RecordId last = 0;
		std::size_t after = 0;
	};

	// Named materials under one owner's ids, handed out in order per range.
	template <class Material>
	class MaterialRegistry
	{
	public:
		using Record = MaterialRecord<Material>;

		struct Published
		{
			const Record* record = nullptr;  // null when no id is left
			IngestOutcome outcome = IngestOutcome::kPublished;
		};

		MaterialRegistry(RecordId a_first, RecordId a_last, OverflowIds a_overflow = {}) :
			_first(a_first), _last(a_last), _overflow(a_overflow), _next(a_first), _nextOverflow(a_overflow.first),
			_slotCount(static_cast<std::size_t>((std::max)(a_last, a_overflow.last) - a_first) + 1),
			_slots(std::make_unique<std::atomic<const Record*>[]>(_slotCount)),
			_order(std::make_unique<RecordId[]>(_slotCount))
		{}

		// Keeps the first material of a name. a_mayOverflow allows either range.
		[[nodiscard]] Published Publish(std::string_view a_name, Material a_material, bool a_mayOverflow = false)
		{
			const auto key = util::ToLowerAscii(a_name);
			std::unique_lock lock(_lock);
			if (const auto found = _byName.find(key); found != _byName.end())
				return { found->second, found->second->material == a_material ? IngestOutcome::kReused : IngestOutcome::kChangedOnDisk };
			const bool overflow = a_mayOverflow && _nextOverflow <= _overflow.last && _next - _first >= _overflow.after;
			if (!overflow && _next > _last)
				return {};
			const auto id = static_cast<RecordId>(overflow ? _nextOverflow++ : _next++);
			const auto* record = Append({ id, key, std::move(a_material) });
			_count.fetch_add(1, std::memory_order_release);
			return { record };
		}

		// Gives an overflow record a main id. Null when none is left.
		[[nodiscard]] const Record* MoveToMain(const Record& a_record)
		{
			std::unique_lock lock(_lock);
			const auto& current = *_byName.at(a_record.name);
			if (current.id <= _last)
				return &current;
			if (_next > _last)
				return nullptr;
			return Append({ static_cast<RecordId>(_next++), current.name, current.material, current.id });
		}

		// Publishes a saved edit under a_id; earlier pointers stay valid.
		void Replace(RecordId a_id, Material a_material)
		{
			std::unique_lock lock(_lock);
			if (const auto* record = Get(a_id))
				Store({ record->id, record->name, std::move(a_material), record->movedFrom });
		}

		[[nodiscard]] const Record* Find(std::string_view a_name) const
		{
			std::shared_lock lock(_lock);
			const auto found = _byName.find(util::ToLowerAscii(a_name));
			return found == _byName.end() ? nullptr : found->second;
		}

		// Lock-free; null for 0, another owner's ids and unpublished ids.
		// A moved id gives the record under its new one.
		[[nodiscard]] const Record* Get(RecordId a_id) const noexcept
		{
			if (a_id < _first || a_id - _first >= _slotCount)
				return nullptr;
			return _slots[a_id - _first].load(std::memory_order_acquire);
		}

		// The id published a_index-th, below IdCount().
		[[nodiscard]] RecordId IdAt(std::size_t a_index) const noexcept { return _order[a_index]; }
		// A moved record holds two ids.
		[[nodiscard]] std::size_t IdCount() const noexcept { return _idCount.load(std::memory_order_acquire); }
		[[nodiscard]] std::size_t Count() const noexcept { return _count.load(std::memory_order_acquire); }

	private:
		const Record* Append(Record a_record)
		{
			const auto* record = Store(std::move(a_record));
			const auto index = IdCount();
			_order[index] = record->id;
			_idCount.store(index + 1, std::memory_order_release);
			return record;
		}

		const Record* Store(Record a_record)
		{
			const auto* record = _owned.emplace_back(std::make_unique<const Record>(std::move(a_record))).get();
			_byName[record->name] = record;
			_slots[record->id - _first].store(record, std::memory_order_release);
			if (record->movedFrom != 0)
				_slots[record->movedFrom - _first].store(record, std::memory_order_release);
			return record;
		}

		const RecordId _first;
		const RecordId _last;
		const OverflowIds _overflow;
		// Wider than an id, so they can pass the last one.
		std::size_t _next;
		std::size_t _nextOverflow;
		const std::size_t _slotCount;
		std::unique_ptr<std::atomic<const Record*>[]> _slots;
		std::unique_ptr<RecordId[]> _order;
		std::atomic<std::size_t> _idCount{ 0 };
		std::atomic<std::size_t> _count{ 0 };
		mutable std::shared_mutex _lock;
		std::unordered_map<std::string, const Record*> _byName;
		std::vector<std::unique_ptr<const Record>> _owned;
	};
}
