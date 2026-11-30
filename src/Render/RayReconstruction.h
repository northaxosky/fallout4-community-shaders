#pragma once

#include "Render/TemporalProvider.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <utility>

// DLSS Ray Reconstruction runs as DLSS super resolution when a producer (path tracing)
// supplies its guide inputs. The producer registers a source; the DLSS provider queries it.
namespace cs::render::temporal::ray_reconstruction
{
	using Source = std::function<RayReconstructionInputs()>;

	namespace detail
	{
		inline std::mutex& Mutex()
		{
			static std::mutex mutex;
			return mutex;
		}
		inline Source& Producer()
		{
			static Source source;
			return source;
		}
		inline std::atomic_bool& Supported()
		{
			static std::atomic_bool supported{ false };
			return supported;
		}
	}

	// Register during Load; the source runs on the render thread.
	inline void SetSource(Source a_source)
	{
		std::scoped_lock lock(detail::Mutex());
		detail::Producer() = std::move(a_source);
	}

	// Render thread. Empty unless a producer has inputs for this frame.
	[[nodiscard]] inline RayReconstructionInputs Query()
	{
		Source source;
		{
			std::scoped_lock lock(detail::Mutex());
			source = detail::Producer();
		}
		return source ? source() : RayReconstructionInputs{};
	}

	// Set by the Streamline runtime once the DLSS RR feature is checked on the adapter.
	inline void SetSupported(bool a_supported) noexcept { detail::Supported().store(a_supported, std::memory_order_release); }
	[[nodiscard]] inline bool IsSupported() noexcept { return detail::Supported().load(std::memory_order_acquire); }
}
