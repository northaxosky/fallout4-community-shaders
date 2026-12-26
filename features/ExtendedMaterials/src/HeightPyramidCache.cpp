#include "HeightPyramidCache.h"

#include "Render/Annotation.h"
#include "Render/ComputePasses.h"
#include "Render/ComputeScope.h"
#include "Render/Engine.h"
#include "Render/FrameBindings.h"
#include "Utils/CSUtil.h"

#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace cs::features::extended_materials
{
	namespace
	{
		// Mirrors ExtendedMaterialsHeightPyramidLayout.hlsli.
		constexpr std::uint32_t kPyramidWidth = 192;
		constexpr std::uint32_t kPyramidHeight = 128;
		constexpr std::uint32_t kBaseCells = 128;
		constexpr std::uint32_t kLevels = 8;
		constexpr std::uint32_t kInfoTexelX = 129;
		constexpr std::uint32_t kInfoTexelY = 127;
		constexpr std::uint32_t kGroupSize = 8;

		constexpr const wchar_t* kBuildShader = L"Data\\Shaders\\ExtendedMaterials\\HeightPyramid.cs.hlsl";

		// Private-data key of the release watcher on a height texture view.
		constexpr GUID kReleaseWatcherGuid = { 0x6b1f2c3e, 0x8d47, 0x4a51, { 0x9e, 0x2b, 0x71, 0x0c, 0x4d, 0x95, 0xa3, 0x6f } };

		struct alignas(16) BuildCB
		{
			std::uint32_t Channel;
			std::uint32_t Level;
			std::uint32_t Slice;
			std::uint32_t Pad;
		};
		static_assert(sizeof(BuildCB) == 16);

		std::uint64_t MakeKey(std::uintptr_t a_source, std::uint32_t a_channel) noexcept
		{
			return (static_cast<std::uint64_t>(a_source) << 2) | (a_channel & 3u);
		}
	}

	// Watchers fire on any thread; never call D3D under the mutex (deadlock).
	struct HeightPyramidCache::Registry
	{
		struct Entry
		{
			std::uint16_t slice;
			std::uint32_t lastUsedFrame;
		};

		std::mutex mutex;
		std::unordered_map<std::uint64_t, Entry> entries;
		std::unordered_set<std::uintptr_t> watched;
		std::vector<std::uint16_t> freeSlices;

		void Forget(std::uintptr_t a_source)
		{
			const std::scoped_lock lock(mutex);
			for (std::uint32_t channel = 0; channel < 4; ++channel) {
				const auto it = entries.find(MakeKey(a_source, channel));
				if (it != entries.end()) {
					freeSlices.push_back(it->second.slice);
					entries.erase(it);
				}
			}
			watched.erase(a_source);
		}

		// A free slice, else the oldest one unused this frame, else kFullRangeSlice.
		std::uint16_t Allocate(std::uint32_t a_frame)
		{
			const std::scoped_lock lock(mutex);
			if (!freeSlices.empty()) {
				const auto slice = freeSlices.back();
				freeSlices.pop_back();
				return slice;
			}
			auto oldest = entries.end();
			for (auto it = entries.begin(); it != entries.end(); ++it) {
				if (it->second.lastUsedFrame != a_frame && (oldest == entries.end() || it->second.lastUsedFrame < oldest->second.lastUsedFrame))
					oldest = it;
			}
			if (oldest == entries.end())
				return kFullRangeSlice;
			const auto slice = oldest->second.slice;
			entries.erase(oldest);
			return slice;
		}
	};

	namespace
	{
		// View private data: forgets its pyramids before the address is reused.
		class ReleaseWatcher final : public ::IUnknown
		{
		public:
			ReleaseWatcher(std::weak_ptr<HeightPyramidCache::Registry> a_registry, std::uintptr_t a_source) :
				_registry(std::move(a_registry)), _source(a_source) {}

			HRESULT STDMETHODCALLTYPE QueryInterface(REFIID a_iid, void** a_object) override
			{
				if (!a_object)
					return E_POINTER;
				if (a_iid == __uuidof(::IUnknown)) {
					*a_object = static_cast<::IUnknown*>(this);
					AddRef();
					return S_OK;
				}
				*a_object = nullptr;
				return E_NOINTERFACE;
			}

			ULONG STDMETHODCALLTYPE AddRef() override { return ++_references; }

			ULONG STDMETHODCALLTYPE Release() override
			{
				const ULONG remaining = --_references;
				if (remaining == 0) {
					if (const auto registry = _registry.lock())
						registry->Forget(_source);
					delete this;
				}
				return remaining;
			}

		private:
			std::atomic<ULONG> _references = 1;
			std::weak_ptr<HeightPyramidCache::Registry> _registry;
			std::uintptr_t _source;
		};
	}

	void HeightPyramidCache::CompileShaders()
	{
		_passes[0] = util::RequireComputeShader("ExtendedMaterials/HeightPyramidBase.CS", kBuildShader, { { "PASS", "0" } });
		_passes[1] = util::RequireComputeShader("ExtendedMaterials/HeightPyramidReduce.CS", kBuildShader, { { "PASS", "1" } });
		_passes[2] = util::RequireComputeShader("ExtendedMaterials/HeightPyramidDilate.CS", kBuildShader, { { "PASS", "2" } });
	}

	ID3D11ShaderResourceView* HeightPyramidCache::Find(ID3D11ShaderResourceView* a_source, std::uint32_t a_channel)
	{
		if (!_registry)
			return nullptr;
		const std::scoped_lock lock(_registry->mutex);
		const auto it = _registry->entries.find(MakeKey(reinterpret_cast<std::uintptr_t>(a_source), a_channel));
		if (it == _registry->entries.end())
			return nullptr;
		it->second.lastUsedFrame = engine::GetFrameCount();
		return _sliceViews[it->second.slice].get();
	}

	ID3D11ShaderResourceView* HeightPyramidCache::Acquire(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_source, std::uint32_t a_channel)
	{
		if (auto* view = Find(a_source, a_channel))
			return view;
		if (!_registry)
			Allocate(a_context);

		D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
		a_source->GetDesc(&desc);
		if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || !WatchRelease(a_source))
			return _sliceViews[kFullRangeSlice].get();

		const auto frame = engine::GetFrameCount();
		const auto slice = _registry->Allocate(frame);
		if (slice != kFullRangeSlice) {
			Build(a_context, a_source, a_channel, slice);
			const std::scoped_lock lock(_registry->mutex);
			_registry->entries[MakeKey(reinterpret_cast<std::uintptr_t>(a_source), a_channel)] = { slice, frame };
		}
		return _sliceViews[slice].get();
	}

	void HeightPyramidCache::Allocate(ID3D11DeviceContext* a_context)
	{
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = kPyramidWidth;
		desc.Height = kPyramidHeight;
		desc.MipLevels = 1;
		desc.ArraySize = kSliceCount;
		desc.Format = DXGI_FORMAT_R8G8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		auto pyramids = std::make_unique<buffer::Texture2D>(desc);
		pyramids->CreateUAV();
		pyramids->SetName("ExtendedMaterials/HeightPyramids", {}, "ExtendedMaterials/HeightPyramids.UAV");

		// FO4: prepass draws carry no slice index, so each binds its slice alone.
		std::vector<winrt::com_ptr<ID3D11ShaderResourceView>> sliceViews(kSliceCount);
		auto* device = engine::GetDevice();
		for (std::uint32_t slice = 0; slice < kSliceCount; ++slice) {
			const CD3D11_SHADER_RESOURCE_VIEW_DESC view(D3D11_SRV_DIMENSION_TEXTURE2DARRAY, desc.Format, 0, 1, slice, 1);
			DX::ThrowIfFailed(device->CreateShaderResourceView(pyramids->resource.get(), &view, sliceViews[slice].put()));
		}

		auto scratch = render::CreateComputeTexture(kPyramidWidth, kPyramidHeight, DXGI_FORMAT_R32_UINT, "ExtendedMaterials/HeightPyramidScratch");
		auto buildCB = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<BuildCB>());
		buildCB->SetName("ExtendedMaterials/HeightPyramidBuildCB");

		// Slice 0's info texel reads as a 128x128 source, one texel per base cell.
		std::vector<std::uint8_t> fullRange(kPyramidWidth * kPyramidHeight * 2);
		for (std::size_t i = 1; i < fullRange.size(); i += 2)
			fullRange[i] = 255;
		constexpr std::size_t info = (kInfoTexelY * kPyramidWidth + kInfoTexelX) * 2;
		fullRange[info] = 7;
		fullRange[info + 1] = 7;
		a_context->UpdateSubresource(pyramids->resource.get(), D3D11CalcSubresource(0, kFullRangeSlice, 1), nullptr, fullRange.data(), kPyramidWidth * 2, 0);

		auto registry = std::make_shared<Registry>();
		registry->freeSlices.reserve(kSliceCount);
		for (std::uint32_t slice = kSliceCount - 1; slice > kFullRangeSlice; --slice)
			registry->freeSlices.push_back(static_cast<std::uint16_t>(slice));

		_pyramids = std::move(pyramids);
		_sliceViews = std::move(sliceViews);
		_scratch = std::move(scratch);
		_buildCB = std::move(buildCB);
		_registry = std::move(registry);
		_allocated.store(true, std::memory_order_relaxed);
	}

	bool HeightPyramidCache::WatchRelease(ID3D11ShaderResourceView* a_source)
	{
		const auto key = reinterpret_cast<std::uintptr_t>(a_source);
		{
			const std::scoped_lock lock(_registry->mutex);
			if (_registry->watched.contains(key))
				return true;
		}
		winrt::com_ptr<::IUnknown> watcher;
		watcher.attach(new ReleaseWatcher(_registry, key));
		if (FAILED(a_source->SetPrivateDataInterface(kReleaseWatcherGuid, watcher.get())))
			return false;
		const std::scoped_lock lock(_registry->mutex);
		_registry->watched.insert(key);
		return true;
	}

	void HeightPyramidCache::Build(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_source, std::uint32_t a_channel, std::uint16_t a_slice)
	{
		{
			const render::annotation::ScopedEvent event("ExtendedMaterials::HeightPyramid", false);
			const ComputeScope scope(a_context, 1, 0, 2, 0);
			render::ComputePasses passes(a_context, 0, _buildCB->CB());
			auto* scratch = _scratch->uav.get();

			_buildCB->Update(BuildCB{ a_channel, 0, a_slice, 0 });
			passes.Run(_passes[0].get(), { a_source }, { scratch }, kBaseCells, kBaseCells, kGroupSize, "HeightPyramid::Base");
			for (std::uint32_t level = 1; level < kLevels; ++level) {
				_buildCB->Update(BuildCB{ a_channel, level, a_slice, 0 });
				passes.Run(_passes[1].get(), { a_source }, { scratch }, kBaseCells >> level, kBaseCells >> level, kGroupSize, "HeightPyramid::Reduce");
			}
			_buildCB->Update(BuildCB{ a_channel, 0, a_slice, 0 });
			passes.Run(_passes[2].get(), { a_source }, { scratch, _pyramids->uav.get() }, kPyramidWidth, kPyramidHeight, kGroupSize, "HeightPyramid::Dilate");
		}
		// Binding the array as a UAV unbound any slice view the binding cache trusts.
		engine::InvalidateFrameBindings();
		_builds.fetch_add(1, std::memory_order_relaxed);
	}
}
