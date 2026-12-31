#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cs::util
{
	// Undo and redo for any kind of editing; the main thread owns it.
	class UndoHistory
	{
	public:
		struct Snapshot
		{
			virtual ~Snapshot() = default;
			// a_other comes from the same target.
			virtual bool Equals(const Snapshot& a_other) const = 0;
		};
		using SnapshotPtr = std::shared_ptr<const Snapshot>;
		using Result = std::expected<void, std::string>;

		template <class T>
		struct Value final : Snapshot
		{
			explicit Value(T a_value) :
				value(std::move(a_value)) {}
			bool Equals(const Snapshot& a_other) const override { return value == static_cast<const Value&>(a_other).value; }

			T value;
		};

		template <class T>
		static SnapshotPtr Capture(T a_value)
		{
			return std::make_shared<const Value<T>>(std::move(a_value));
		}

		// The value inside a snapshot made by Capture<T>.
		template <class T>
		static const T& Get(const Snapshot& a_snapshot)
		{
			return static_cast<const Value<T>&>(a_snapshot).value;
		}

		// Its functions look the thing up; an entry may outlive it.
		struct Target
		{
			// Names the thing in the undo and redo notifications.
			std::string label;
			// Null once the thing is gone, which drops its entries.
			std::function<SnapshotPtr()> capture;
			std::function<Result(const Snapshot&)> restore;
		};

		// Runs a_change and records it when the target's state differs after.
		void Change(Target a_target, const std::function<void()>& a_change);

		// The stepped target's label, or null with nothing left; a failed step stays.
		std::expected<std::optional<std::string>, std::string> Undo() { return Step(_undo, _redo); }
		std::expected<std::optional<std::string>, std::string> Redo() { return Step(_redo, _undo); }

		std::size_t UndoCount() const noexcept { return _undo.size(); }
		std::size_t RedoCount() const noexcept { return _redo.size(); }

		void Clear() noexcept;

	private:
		struct Entry
		{
			Target target;
			SnapshotPtr state;
		};

		static constexpr std::size_t kMaxEntries = 100;

		static std::expected<std::optional<std::string>, std::string> Step(std::vector<Entry>& a_from, std::vector<Entry>& a_to);

		std::vector<Entry> _undo;
		std::vector<Entry> _redo;
	};
}
