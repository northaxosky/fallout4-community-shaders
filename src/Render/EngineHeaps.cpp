#include "Render/EngineHeaps.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"

#include <utility>

namespace cs::engine
{
	namespace
	{
		auto* L = cs::log::Get("cs.render.heaps");
	}

	bool RequestsDone(const RE::BSTAtomicValue<std::uint32_t>& a_pending) noexcept
	{
		auto& value = const_cast<std::uint32_t&>(a_pending.load_unchecked());
		return std::atomic_ref<std::uint32_t>{ value }.load(std::memory_order_acquire) == 0;
	}

	bool IsUploaded(const RE::BSGraphics::Buffer* a_buffer) noexcept
	{
		return a_buffer && a_buffer->buffer && !a_buffer->pendingCopy && RequestsDone(a_buffer->pendingRequests);
	}

	bool IsHeapReady(const RE::BSGraphics::Buffer* a_buffer) noexcept
	{
		return IsUploaded(a_buffer) && a_buffer->heapAllocated;
	}

	EngineHeapViews& GetEngineHeapViews() noexcept
	{
		static EngineHeapViews views;
		return views;
	}

	int EngineHeapViews::Slot(RE::BSGraphics::Buffer& a_buffer)
	{
		auto* buffer = reinterpret_cast<ID3D11Buffer*>(a_buffer.buffer);
		if (const auto found = Find(buffer, _count.load(std::memory_order_acquire)); found >= 0)
			return found;

		const std::scoped_lock lock{ _mutex };
		const auto count = _count.load(std::memory_order_relaxed);
		if (const auto found = Find(buffer, count); found >= 0)
			return found;
		auto* device = GetDevice();
		if (!device || count >= kEngineHeapCount)
			return -1;

		D3D11_BUFFER_DESC desc{};
		buffer->GetDesc(&desc);
		if (!(desc.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS))
			return -1;
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		view.Format = DXGI_FORMAT_R32_TYPELESS;
		view.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
		view.BufferEx.NumElements = desc.ByteWidth / 4;
		view.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
		winrt::com_ptr<ID3D11ShaderResourceView> raw;
		if (FAILED(device->CreateShaderResourceView(buffer, &view, raw.put())))
			return -1;
		// Colours load through the input assembler's format conversion.
		D3D11_SHADER_RESOURCE_VIEW_DESC colors{};
		colors.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		colors.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
		colors.Buffer.NumElements = desc.ByteWidth / 4;
		winrt::com_ptr<ID3D11ShaderResourceView> color;
		if (FAILED(device->CreateShaderResourceView(buffer, &colors, color.put())))
			return -1;
		cs::render::annotation::SetName(raw.get(), "EngineHeaps::Raw.SRV");
		cs::render::annotation::SetName(color.get(), "EngineHeaps::Color.SRV");
		_entries[count].raw = std::move(raw);
		_entries[count].color = std::move(color);
		_entries[count].buffer.store(buffer, std::memory_order_relaxed);
		_count.store(count + 1, std::memory_order_release);
		L->info("Engine geometry heap {} is {} MiB", count, desc.ByteWidth >> 20);
		return static_cast<int>(count);
	}

	void EngineHeapViews::CopyRaw(Views a_views) const noexcept
	{
		Copy(a_views, &Entry::raw);
	}

	void EngineHeapViews::CopyColor(Views a_views) const noexcept
	{
		Copy(a_views, &Entry::color);
	}

	void EngineHeapViews::Copy(Views a_views, winrt::com_ptr<ID3D11ShaderResourceView> Entry::* a_view) const noexcept
	{
		const auto count = _count.load(std::memory_order_acquire);
		for (std::uint32_t i = 0; i < kEngineHeapCount; ++i)
			a_views[i] = i < count ? (_entries[i].*a_view).get() : nullptr;
	}

	int EngineHeapViews::Find(const ID3D11Buffer* a_buffer, std::uint32_t a_count) const noexcept
	{
		for (std::uint32_t i = 0; i < a_count; ++i) {
			if (_entries[i].buffer.load(std::memory_order_relaxed) == a_buffer)
				return static_cast<int>(i);
		}
		return -1;
	}
}
