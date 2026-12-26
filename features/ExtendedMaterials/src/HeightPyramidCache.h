#pragma once

#include "Utils/CSBuffer.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace cs::features::extended_materials
{
	// Conservative (min, max) height pyramids, built once per view and channel.
	class HeightPyramidCache
	{
	public:
		static constexpr std::uint32_t kSliceCount = 512;

		// Compiles the build passes; throws on failure. No GPU memory yet.
		void CompileShaders();
		// The view's one-slice pyramid, or null until Acquire builds it.
		[[nodiscard]] ID3D11ShaderResourceView* Find(ID3D11ShaderResourceView* a_source, std::uint32_t a_channel);
		// Render thread: builds now, allocates on first use, throws on failure.
		[[nodiscard]] ID3D11ShaderResourceView* Acquire(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_source, std::uint32_t a_channel);

		[[nodiscard]] bool Allocated() const noexcept { return _allocated.load(std::memory_order_relaxed); }
		[[nodiscard]] std::uint64_t Builds() const noexcept { return _builds.load(std::memory_order_relaxed); }

		struct Registry;

	private:
		// Stands in for a texture without a pyramid; the trace skips nothing.
		static constexpr std::uint16_t kFullRangeSlice = 0;

		void Allocate(ID3D11DeviceContext* a_context);
		[[nodiscard]] bool WatchRelease(ID3D11ShaderResourceView* a_source);
		void Build(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_source, std::uint32_t a_channel, std::uint16_t a_slice);

		std::shared_ptr<Registry> _registry;
		std::unique_ptr<buffer::Texture2D> _pyramids;
		std::vector<winrt::com_ptr<ID3D11ShaderResourceView>> _sliceViews;
		std::unique_ptr<buffer::Texture2D> _scratch;
		std::unique_ptr<buffer::ConstantBuffer> _buildCB;
		std::array<winrt::com_ptr<ID3D11ComputeShader>, 3> _passes;
		std::atomic_bool _allocated{ false };
		std::atomic_uint64_t _builds{ 0 };
	};
}
