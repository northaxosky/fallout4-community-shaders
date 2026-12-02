#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <type_traits>
#include <unordered_set>

#include <spdlog/spdlog.h>

// CS_LOG_ONCE logs only on first hit; each macro has independent thread-local state per expansion site.
#define CS_LOG_ONCE(logger, level, ...)                   \
	do {                                                  \
		static thread_local bool csLogOnceLogged = false; \
		if (!csLogOnceLogged) {                           \
			csLogOnceLogged = true;                       \
			(logger)->log((level), __VA_ARGS__);          \
		}                                                 \
	} while (0)

#define CS_LOG_ONCE_BY_KEY(logger, level, key, ...)                        \
	do {                                                                   \
		const auto csLogOnceKey = (key);                                   \
		using CsLogOnceKey = std::decay_t<decltype(csLogOnceKey)>;         \
		static thread_local std::unordered_set<CsLogOnceKey> csLogOnceSet; \
		if (csLogOnceSet.insert(csLogOnceKey).second) {                    \
			(logger)->log((level), __VA_ARGS__);                           \
		}                                                                  \
	} while (0)

// CS_LOG_ONCE_BY_KEY_GLOBAL is the same, but one set per expansion site is shared by every thread.
#define CS_LOG_ONCE_BY_KEY_GLOBAL(logger, level, key, ...)             \
	do {                                                               \
		const auto csLogOnceKey = (key);                               \
		using CsLogOnceKey = std::decay_t<decltype(csLogOnceKey)>;     \
		static std::mutex csLogOnceMutex;                              \
		static std::unordered_set<CsLogOnceKey> csLogOnceSet;          \
		bool csLogOnceFirst;                                           \
		{                                                              \
			std::scoped_lock csLogOnceLock(csLogOnceMutex);            \
			csLogOnceFirst = csLogOnceSet.insert(csLogOnceKey).second; \
		}                                                              \
		if (csLogOnceFirst) {                                          \
			(logger)->log((level), __VA_ARGS__);                       \
		}                                                              \
	} while (0)

// CS_LOG_EVERY_MS logs on the first hit and at most once per interval.
#define CS_LOG_EVERY_MS(logger, ms, level, ...)                                                  \
	do {                                                                                         \
		using CsLogEveryMsClock = std::chrono::steady_clock;                                     \
		static thread_local bool csLogEveryMsLogged = false;                                     \
		static thread_local CsLogEveryMsClock::time_point csLogEveryMsLast;                      \
		const auto csLogEveryMsNow = CsLogEveryMsClock::now();                                   \
		const auto csLogEveryMsInterval =                                                        \
			std::chrono::milliseconds{ static_cast<std::chrono::milliseconds::rep>(ms) };        \
		if (!csLogEveryMsLogged || csLogEveryMsNow - csLogEveryMsLast >= csLogEveryMsInterval) { \
			csLogEveryMsLogged = true;                                                           \
			csLogEveryMsLast = csLogEveryMsNow;                                                  \
			(logger)->log((level), __VA_ARGS__);                                                 \
		}                                                                                        \
	} while (0)

namespace cs::log
{
	// Reports a value once until it changes, e.g. a repeating host failure.
	template <class T>
	class ChangeLatch
	{
	public:
		// True on the first value and whenever it differs from the last one.
		[[nodiscard]] bool Update(const T& a_value)
		{
			if (_last == a_value)
				return false;
			_last = a_value;
			return true;
		}

		void Reset() noexcept { _last.reset(); }
		[[nodiscard]] bool Latched() const noexcept { return _last.has_value(); }

	private:
		std::optional<T> _last;
	};
}
