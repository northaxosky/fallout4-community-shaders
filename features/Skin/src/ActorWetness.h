#pragma once

#include "SkinSettings.h"
#include "Utils/CSBuffer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace cs::features::skin
{
	// A row per actor: x sweat, y water, z actor height, w submerged height.
	class ActorWetness
	{
	public:
		ActorWetness();

		// Throws when the device cannot create the buffer.
		void Create();

		// Any thread. Never freed: a baked draw keeps its slot. 0 is dry.
		[[nodiscard]] std::uint16_t Slot(std::uint32_t a_formID);
		// Main thread, once per frame.
		void Update(const Settings& a_settings, float a_delta);
		// Dries every actor; slots stay.
		void Reset();
		// Render thread.
		void Upload(ID3D11DeviceContext* a_context);
		[[nodiscard]] ID3D11ShaderResourceView* SRV() const noexcept { return _buffer ? _buffer->SRV() : nullptr; }

		[[nodiscard]] std::uint32_t SlotsUsed() const noexcept { return _slotsUsed.load(std::memory_order_relaxed); }
		[[nodiscard]] std::uint32_t WetActors() const noexcept { return _wetActors.load(std::memory_order_relaxed); }

	private:
		struct Reading
		{
			std::uint32_t formID;
			float4 wetness;
		};

		std::unique_ptr<buffer::StructuredBuffer> _buffer;
		// Main thread only.
		std::vector<Reading> _readings;

		std::mutex _mutex;
		std::unordered_map<std::uint32_t, std::uint16_t> _slots;
		std::vector<float4> _rows;
		// The frame's targets by slot; a slot without one dries.
		std::vector<float4> _targets;
		bool _dirty = true;

		std::atomic<std::uint32_t> _slotsUsed{ 0 };
		std::atomic<std::uint32_t> _wetActors{ 0 };
	};
}
