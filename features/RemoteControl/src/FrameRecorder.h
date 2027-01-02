#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Keeps every frame the shared profiler measures; idle and empty until Start.
namespace cs::features::remote_control::frame_recorder
{
	inline constexpr std::size_t kMaxFrames = 16384;

	enum Marker : std::uint8_t
	{
		kShaderCompile = 1 << 0,
		kLoadingScreen = 1 << 1,
		kCellsMoved = 1 << 2
	};

	struct PassTime
	{
		std::uint32_t pass = 0;  // index into Recording::passes
		float gpuMs = 0.0f;
		float cpuMs = 0.0f;
	};

	// One real frame, from one deferred composite to the next.
	struct Frame
	{
		std::uint64_t sequence = 0;
		float ms = 0.0f;
		std::uint32_t generated = 0;
		std::uint8_t markers = 0;
		bool frameGeneration = false;
		bool timed = false;  // the GPU returned its passes
		std::vector<PassTime> passes;
	};

	struct Pass
	{
		std::string name;
		bool d3d12 = false;
	};

	struct Recording
	{
		std::uint64_t id = 0;
		bool recording = false;
		bool full = false;
		std::vector<Pass> passes;
		std::vector<Frame> frames;
	};

	// Frame thread only. Start and Clear need a finished recording.
	void Start(std::size_t a_frames);
	void Stop() noexcept;
	void Clear() noexcept;
	[[nodiscard]] const Recording& Get() noexcept;
}
