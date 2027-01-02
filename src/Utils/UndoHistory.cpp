#include "UndoHistory.h"

#include <format>

namespace cs::util
{
	void UndoHistory::Change(Target a_target, const std::function<void()>& a_change)
	{
		auto before = a_target.capture();
		a_change();
		const auto after = a_target.capture();
		if (!before || !after || before->Equals(*after))
			return;
		_undo.push_back({ std::move(a_target), std::move(before) });
		if (_undo.size() > kMaxEntries)
			_undo.erase(_undo.begin());
		_redo.clear();
	}

	std::expected<std::optional<std::string>, std::string> UndoHistory::Step(std::vector<Entry>& a_from, std::vector<Entry>& a_to)
	{
		while (!a_from.empty()) {
			auto& entry = a_from.back();
			auto current = entry.target.capture();
			if (!current) {
				a_from.pop_back();
				continue;
			}
			if (auto restored = entry.target.restore(*entry.state); !restored)
				return std::unexpected(std::format("{}: {}", entry.target.label, restored.error()));
			auto label = entry.target.label;
			a_to.push_back({ std::move(entry.target), std::move(current) });
			a_from.pop_back();
			return label;
		}
		return std::nullopt;
	}

	void UndoHistory::Clear() noexcept
	{
		_undo.clear();
		_redo.clear();
	}
}
