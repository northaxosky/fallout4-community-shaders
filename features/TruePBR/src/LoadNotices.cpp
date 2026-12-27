#include "LoadNotices.h"

#include <format>

namespace cs::features::true_pbr
{
	bool LoadNotices::Reject(std::string_view a_name, std::string_view a_reason)
	{
		std::scoped_lock lock(_lock);
		_last = std::format("{}: {}", a_name, a_reason);
		const bool first = _rejectedNames.emplace(a_name).second;
		_rejected.store(_rejectedNames.size(), std::memory_order_relaxed);
		return first;
	}

	bool LoadNotices::Warn(std::string_view a_name, std::string_view a_reason)
	{
		std::scoped_lock lock(_lock);
		const bool first = _warnings.emplace(std::format("{}: {}", a_name, a_reason)).second;
		_warned.store(_warnings.size(), std::memory_order_relaxed);
		return first;
	}

	std::string LoadNotices::LastRejection() const
	{
		std::scoped_lock lock(_lock);
		return _last;
	}

	LoadNotices& Notices()
	{
		static LoadNotices notices;
		return notices;
	}
}
