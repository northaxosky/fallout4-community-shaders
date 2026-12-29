#pragma once

#include "RE/B/BSGraphics.h"

#include <d3d11.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>

#include <winrt/base.h>

namespace cs::engine
{
	inline constexpr std::uint32_t kEngineHeapCount = 8;

	// True once no GPU request is outstanding on the counter.
	[[nodiscard]] bool RequestsDone(const RE::BSTAtomicValue<std::uint32_t>& a_pending) noexcept;
	// Buffers fill asynchronously; true once the contents are on the GPU.
	[[nodiscard]] bool IsUploaded(const RE::BSGraphics::Buffer* a_buffer) noexcept;
	// Uploaded, and suballocated from a shared heap a shader can read.
	[[nodiscard]] bool IsHeapReady(const RE::BSGraphics::Buffer* a_buffer) noexcept;

	// Exactly one of the vertex and full-precision bits means half floats.
	[[nodiscard]] inline bool HasHalfPosition(const RE::BSGraphics::VertexDesc& a_desc) noexcept
	{
		using Vertex = RE::BSGraphics::Vertex;
		return a_desc.HasFlag(Vertex::VF_VERTEX) != a_desc.HasFlag(Vertex::VF_FULLPREC);
	}

	// Whole-heap views of the engine's shared geometry heaps.
	class EngineHeapViews
	{
	public:
		using Views = std::span<ID3D11ShaderResourceView*, kEngineHeapCount>;

		// Heap index, or -1 when the buffer has no usable view.
		[[nodiscard]] int Slot(RE::BSGraphics::Buffer& a_buffer);

		// Null views past the last heap leave their shader slots unbound.
		void CopyRaw(Views a_views) const noexcept;
		// The same bytes as R8G8B8A8_UNORM elements.
		void CopyColor(Views a_views) const noexcept;

	private:
		struct Entry
		{
			std::atomic<const ID3D11Buffer*> buffer{ nullptr };
			winrt::com_ptr<ID3D11ShaderResourceView> raw;
			winrt::com_ptr<ID3D11ShaderResourceView> color;
		};

		[[nodiscard]] int Find(const ID3D11Buffer* a_buffer, std::uint32_t a_count) const noexcept;
		void Copy(Views a_views, winrt::com_ptr<ID3D11ShaderResourceView> Entry::* a_view) const noexcept;

		std::array<Entry, kEngineHeapCount> _entries;
		std::atomic<std::uint32_t> _count{ 0 };
		std::mutex _mutex;
	};

	[[nodiscard]] EngineHeapViews& GetEngineHeapViews() noexcept;
}
