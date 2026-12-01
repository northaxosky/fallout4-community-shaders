#include "Render/Occlusion/OccluderBatch.h"
#include "Render/Occlusion/OccluderPasses.h"
#include "Render/Occlusion/OccluderRecordTable.h"
#include "Render/Occlusion/OrthoFrustum.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/RendererContext.h"
#include "Render/ScopedContextState.h"
#include "Utils/CSBuffer.h"
#include "Utils/CSUtil.h"

#include <d3d11.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include <winrt/base.h>

namespace cs::engine
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skylighting.capture");

		using Flag = RE::BSUtilityShader::Flags;
		using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;

		constexpr std::uint32_t kHeapCount = 8;
		constexpr std::uint32_t kInstanceStride = 80;
		constexpr std::uint32_t kPoolRecords = 1u << 18;
		constexpr std::uint32_t kCullThreads = 64;
		// Mirrors OccluderCullCS.hlsl: survivors per class, then draw args per group.
		constexpr std::uint32_t kArgsHeaderWords = 4;
		constexpr std::uint32_t kArgsWords = kArgsHeaderWords + kMaxBatchGroups * 4;
		static_assert(static_cast<std::uint32_t>(BatchClass::kCount) <= kArgsHeaderWords);
		constexpr std::uint8_t kPlainType = 3;
		constexpr std::uint8_t kMeshLODType = 5;
		// Colour heap views sit past t17, which every stage keeps for depth.
		constexpr std::uint32_t kAlphaRecordSlot = 11;
		constexpr std::uint32_t kHeapColorSlot = 20;
		constexpr std::uint32_t kShaderResourceCount = kHeapColorSlot + kHeapCount;
		// The occlusion technique's alpha sampler filter (SetupMaterial): anisotropic.
		constexpr auto kAlphaFilter = RE::BSGraphics::TextureFilterMode::kAniso;
		// SetupGeometry's alpha reference scale and bias, and its blended reference.
		constexpr float kRefScale = std::bit_cast<float>(0x3B808081u);
		constexpr float kRefBias = std::bit_cast<float>(0x3B80802Cu);
		constexpr float kBlendedRef = std::bit_cast<float>(0x3F7EFEFFu);

		// Techniques the batch reproduces; anything else keeps the engine's pass.
		constexpr std::uint32_t kBatchableTechnique =
			std::to_underlying(Flag::kVertexColors) | std::to_underlying(Flag::kTexture) |
			std::to_underlying(Flag::kNormals) | std::to_underlying(Flag::kBinormalTangent) |
			std::to_underlying(Flag::kRenderShadowMap) | std::to_underlying(Flag::kRenderShadowMapClamped) |
			std::to_underlying(Flag::kCombined) | std::to_underlying(Flag::kInstanced);
		constexpr std::uint32_t kMergeTechnique = std::to_underlying(Flag::kCombined) | std::to_underlying(Flag::kInstanced);
		constexpr std::uint32_t kAlphaTechnique = std::to_underlying(Flag::kAlphaTest);

		using Record = BatchRecord;

		constexpr std::uint32_t kHalfPosition = 1u << 12;

		BatchStats g_stats;
		// Validation can batch one class at a time to bisect a mismatch.
		std::atomic<std::uint32_t> g_classMask{ ~0u };
		std::atomic<bool> g_validating{ false };

		[[nodiscard]] std::uint32_t Load(const std::uint32_t& a_value) noexcept
		{
			return std::atomic_ref<std::uint32_t>{ const_cast<std::uint32_t&>(a_value) }.load(std::memory_order_acquire);
		}

		// Heap blocks fill asynchronously; draw only settled buffers.
		[[nodiscard]] bool Ready(const RE::BSGraphics::Buffer* a_buffer) noexcept
		{
			return a_buffer && a_buffer->buffer && a_buffer->heapAllocated && !a_buffer->pendingCopy &&
			       Load(a_buffer->pendingRequests.load_unchecked()) == 0;
		}

		// One whole-heap raw SRV per engine heap buffer; at most eight exist.
		class HeapTable
		{
		public:
			// Heap index, or -1 when the buffer has no usable view.
			[[nodiscard]] int Slot(RE::BSGraphics::Buffer& a_buffer)
			{
				auto* buffer = reinterpret_cast<ID3D11Buffer*>(a_buffer.buffer);
				if (const auto found = Find(buffer, _count.load(std::memory_order_acquire)); found >= 0)
					return found;

				const std::scoped_lock lock{ _mutex };
				const auto count = _count.load(std::memory_order_relaxed);
				if (const auto found = Find(buffer, count); found >= 0)
					return found;
				auto* device = GetDevice();
				if (!device || count >= kHeapCount)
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
				winrt::com_ptr<ID3D11ShaderResourceView> srv;
				if (FAILED(device->CreateShaderResourceView(buffer, &view, srv.put())))
					return -1;
				// Colours load through the input assembler's format conversion.
				D3D11_SHADER_RESOURCE_VIEW_DESC colors{};
				colors.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
				colors.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
				colors.Buffer.NumElements = desc.ByteWidth / 4;
				winrt::com_ptr<ID3D11ShaderResourceView> colorSrv;
				if (FAILED(device->CreateShaderResourceView(buffer, &colors, colorSrv.put())))
					return -1;
				cs::render::annotation::SetName(srv.get(), "Skylighting/OccluderBatch.Heap.SRV");
				cs::render::annotation::SetName(colorSrv.get(), "Skylighting/OccluderBatch.HeapColor.SRV");
				_entries[count].srv = std::move(srv);
				_entries[count].colorSrv = std::move(colorSrv);
				_entries[count].buffer.store(buffer, std::memory_order_relaxed);
				_count.store(count + 1, std::memory_order_release);
				L->info("occluder batch: heap {} is {} MiB", count, desc.ByteWidth >> 20);
				return static_cast<int>(count);
			}

			// Null views past the last heap leave their shader slots unbound.
			void Bind(std::array<ID3D11ShaderResourceView*, kShaderResourceCount>& a_views) const noexcept
			{
				const auto count = _count.load(std::memory_order_acquire);
				for (std::uint32_t i = 0; i < kHeapCount; ++i) {
					a_views[i] = i < count ? _entries[i].srv.get() : nullptr;
					a_views[kHeapColorSlot + i] = i < count ? _entries[i].colorSrv.get() : nullptr;
				}
			}

		private:
			[[nodiscard]] int Find(const ID3D11Buffer* a_buffer, std::uint32_t a_count) const noexcept
			{
				for (std::uint32_t i = 0; i < a_count; ++i) {
					if (_entries[i].buffer.load(std::memory_order_relaxed) == a_buffer)
						return static_cast<int>(i);
				}
				return -1;
			}

			struct Entry
			{
				std::atomic<const ID3D11Buffer*> buffer{ nullptr };
				winrt::com_ptr<ID3D11ShaderResourceView> srv;
				winrt::com_ptr<ID3D11ShaderResourceView> colorSrv;
			};

			std::array<Entry, kHeapCount> _entries;
			std::atomic<std::uint32_t> _count{ 0 };
			std::mutex _mutex;
		};

		// A pool mirrors each merge shape's record buffer; render thread only.
		class InstancePool
		{
		public:
			void Create()
			{
				D3D11_BUFFER_DESC desc{};
				desc.ByteWidth = kPoolRecords * kInstanceStride;
				desc.Usage = D3D11_USAGE_DEFAULT;
				desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
				desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
				desc.StructureByteStride = kInstanceStride;
				_pool = std::make_unique<cs::buffer::StructuredBuffer>(desc, kPoolRecords);
				_pool->CreateSRV();
				_pool->SetName("Skylighting/OccluderBatch.Instances");
				_free = { { 0, kPoolRecords } };
			}

			[[nodiscard]] ID3D11ShaderResourceView* View() const noexcept { return _pool->SRV(); }

			// Pinned until Release; the held reference keeps the address unique.
			[[nodiscard]] std::optional<std::uint32_t> Acquire(ID3D11Buffer* a_source)
			{
				if (const auto found = _entries.find(a_source); found != _entries.end()) {
					++found->second->refs;
					return found->second->first;
				}

				D3D11_BUFFER_DESC desc{};
				a_source->GetDesc(&desc);
				if (desc.StructureByteStride != kInstanceStride || desc.ByteWidth == 0 ||
					desc.ByteWidth % kInstanceStride != 0 || !(desc.BindFlags & D3D11_BIND_SHADER_RESOURCE))
					return std::nullopt;
				const std::uint32_t count = desc.ByteWidth / kInstanceStride;

				const auto first = Allocate(count);
				if (!first)
					return std::nullopt;
				auto entry = std::make_unique<Entry>();
				entry->source.copy_from(a_source);
				entry->first = *first;
				entry->count = count;
				entry->refs = 1;
				_pending.push_back(entry.get());
				_entries.emplace(a_source, std::move(entry));
				_used += count;
				return first;
			}

			void Release(ID3D11Buffer* a_source)
			{
				const auto found = _entries.find(a_source);
				if (found == _entries.end() || --found->second->refs)
					return;
				auto& entry = *found->second;
				if (!entry.uploaded)
					std::erase(_pending, &entry);
				Free(entry.first, entry.count);
				_used -= entry.count;
				_entries.erase(found);
				g_stats.poolRecords.store(_used, std::memory_order_relaxed);
			}

			// Copies each new shape's records in once, before the draw that reads them.
			void Flush(ID3D11DeviceContext* a_context)
			{
				for (auto* entry : _pending) {
					const D3D11_BOX box{ 0, 0, 0, entry->count * kInstanceStride, 1, 1 };
					a_context->CopySubresourceRegion(
						_pool->Resource(), 0, entry->first * kInstanceStride, 0, 0, entry->source.get(), 0, &box);
					entry->uploaded = true;
				}
				_pending.clear();
				g_stats.poolRecords.store(_used, std::memory_order_relaxed);
			}

		private:
			struct Entry
			{
				winrt::com_ptr<ID3D11Buffer> source;
				std::uint32_t first = 0;
				std::uint32_t count = 0;
				std::uint32_t refs = 0;
				bool uploaded = false;
			};

			[[nodiscard]] std::optional<std::uint32_t> Allocate(std::uint32_t a_count)
			{
				for (auto it = _free.begin(); it != _free.end(); ++it) {
					if (it->second < a_count)
						continue;
					const auto first = it->first;
					const auto left = it->second - a_count;
					_free.erase(it);
					if (left)
						_free.emplace(first + a_count, left);
					return first;
				}
				return std::nullopt;
			}

			void Free(std::uint32_t a_first, std::uint32_t a_count)
			{
				auto next = _free.lower_bound(a_first);
				if (next != _free.begin()) {
					auto previous = std::prev(next);
					if (previous->first + previous->second == a_first) {
						a_first = previous->first;
						a_count += previous->second;
						_free.erase(previous);
					}
				}
				if (next != _free.end() && a_first + a_count == next->first) {
					a_count += next->second;
					_free.erase(next);
				}
				_free.emplace(a_first, a_count);
			}

			std::unique_ptr<cs::buffer::StructuredBuffer> _pool;
			std::unordered_map<ID3D11Buffer*, std::unique_ptr<Entry>> _entries;
			std::vector<Entry*> _pending;
			std::map<std::uint32_t, std::uint32_t> _free;
			std::uint32_t _used = 0;
		};

		// Mirrors OccluderCullCS.hlsl Cull.
		struct CullConstants
		{
			float origin[4];
			float depthAxis[4];
			float upAxis[4];
			float rightAxis[4];
			float extents[4];
			float range[4];
			std::uint32_t counts[4];
		};
		static_assert(sizeof(CullConstants) % 16 == 0);

		// Draw-side state: shaders, raster variants, cull and draw buffers.
		struct Resources
		{
			winrt::com_ptr<ID3DDeviceContextState> state;
			// By merge-instanced, then alpha-tested.
			std::array<std::array<winrt::com_ptr<ID3D11VertexShader>, 2>, 2> shaders;
			winrt::com_ptr<ID3D11PixelShader> alpha;
			winrt::com_ptr<ID3D11ComputeShader> cull;
			winrt::com_ptr<ID3D11RasterizerState> cullBack;
			winrt::com_ptr<ID3D11RasterizerState> cullNone;
			winrt::com_ptr<ID3D11DepthStencilState> depth;
			std::unique_ptr<cs::buffer::ConstantBuffer> drawConstants;
			std::unique_ptr<cs::buffer::ConstantBuffer> cullConstants;
			winrt::com_ptr<ID3D11Buffer> args;
			winrt::com_ptr<ID3D11UnorderedAccessView> argsView;
			winrt::com_ptr<ID3D11Buffer> readback;
			// Validation: readback holds the last draw's survivor counts.
			bool readbackPending = false;
			std::unique_ptr<cs::buffer::StructuredBuffer> chunks;
			std::uint32_t chunkCapacity = 0;
			// Each group's first chunk; the cull appends from there.
			std::unique_ptr<cs::buffer::StructuredBuffer> groupBase;
		};

		HeapTable g_heaps;
		InstancePool g_pool;
		std::unique_ptr<Resources> g_resources;

		// SetupGeometry's cb2 rows: scaled rotation transposed, then translation.
		void FillWorld(Record& a_record, const RE::NiTransform& a_world) noexcept
		{
			const auto& rotate = a_world.rotate;
			const float scale = a_world.scale;
			const float translate[3]{ a_world.translate.x, a_world.translate.y, a_world.translate.z };
			for (std::size_t column = 0; column < 3; ++column) {
				a_record.world[0][column] = rotate.entry[column].x * scale;
				a_record.world[1][column] = rotate.entry[column].y * scale;
				a_record.world[2][column] = rotate.entry[column].z * scale;
				a_record.world[3][column] = rotate.entry[column].w * scale;
			}
			a_record.world[0][3] = translate[0];
			a_record.world[1][3] = translate[1];
			a_record.world[2][3] = translate[2];
			a_record.world[3][3] = 1.0f;
		}

		// Names the first technique bit the batch does not reproduce.
		[[nodiscard]] BatchFallback UnbatchableReason(std::uint32_t a_bits) noexcept
		{
			if (a_bits & std::to_underlying(Flag::kAdditionalAlphaMask))
				return BatchFallback::kAlphaMask;
			if (a_bits & std::to_underlying(Flag::kTreeAnim))
				return BatchFallback::kTreeAnim;
			return BatchFallback::kTechniqueOther;
		}

		[[nodiscard]] bool IsMeshLOD(RE::BSGeometry& a_geometry) noexcept
		{
			static const REL::Relocation<const RE::NiRTTI*> rtti{ RE::BSMeshLODTriShape::Ni_RTTI };
			return a_geometry.GetRTTI() == rtti.get();
		}

		[[nodiscard]] std::unique_ptr<Resources> CreateResources()
		{
			auto* device = GetDevice();
			if (!device)
				return nullptr;
			auto resources = std::make_unique<Resources>();
			resources->state = cs::render::CreateContextState(device);

			for (std::size_t merge = 0; merge < 2; ++merge) {
				for (std::size_t alpha = 0; alpha < 2; ++alpha) {
					std::vector<std::pair<const char*, const char*>> defines;
					if (merge)
						defines.emplace_back("MERGE_INSTANCED", "");
					if (alpha)
						defines.emplace_back("ALPHA_TEST", "");
					resources->shaders[merge][alpha] = cs::util::CompileVertexShader(L"Data\\Shaders\\FO4\\OccluderBatchVS.hlsl", defines);
					if (!resources->shaders[merge][alpha])
						return nullptr;
				}
			}
			resources->alpha = cs::util::CompilePixelShader(L"Data\\Shaders\\FO4\\OccluderBatchAlphaPS.hlsl");
			if (!resources->alpha)
				return nullptr;
			resources->cull = cs::util::CompileComputeShader(L"Data\\Shaders\\FO4\\OccluderCullCS.hlsl");
			if (!resources->cull)
				return nullptr;

			// Probes are volume points, so the map keeps true depth; no raster bias.
			D3D11_RASTERIZER_DESC raster{};
			raster.FillMode = D3D11_FILL_SOLID;
			raster.CullMode = D3D11_CULL_BACK;
			raster.FrontCounterClockwise = TRUE;
			raster.DepthClipEnable = TRUE;
			DX::ThrowIfFailed(device->CreateRasterizerState(&raster, resources->cullBack.put()));
			raster.CullMode = D3D11_CULL_NONE;
			DX::ThrowIfFailed(device->CreateRasterizerState(&raster, resources->cullNone.put()));

			D3D11_DEPTH_STENCIL_DESC depth{};
			depth.DepthEnable = TRUE;
			depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			DX::ThrowIfFailed(device->CreateDepthStencilState(&depth, resources->depth.put()));

			resources->drawConstants = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc(16, false));
			resources->drawConstants->SetName("Skylighting/OccluderBatch.Draw");

			resources->cullConstants = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc<CullConstants>(false));
			resources->cullConstants->SetName("Skylighting/OccluderBatch.Cull");

			D3D11_BUFFER_DESC desc{};
			desc.ByteWidth = sizeof(std::uint32_t) * kArgsWords;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS | D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
			DX::ThrowIfFailed(device->CreateBuffer(&desc, nullptr, resources->args.put()));
			cs::render::annotation::SetName(resources->args.get(), "Skylighting/OccluderBatch.Args");
			const D3D11_UNORDERED_ACCESS_VIEW_DESC argsView{
				.Format = DXGI_FORMAT_R32_TYPELESS,
				.ViewDimension = D3D11_UAV_DIMENSION_BUFFER,
				.Buffer = { .FirstElement = 0, .NumElements = kArgsWords, .Flags = D3D11_BUFFER_UAV_FLAG_RAW }
			};
			DX::ThrowIfFailed(device->CreateUnorderedAccessView(resources->args.get(), &argsView, resources->argsView.put()));
			desc.Usage = D3D11_USAGE_STAGING;
			desc.BindFlags = 0;
			desc.MiscFlags = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			desc.ByteWidth = sizeof(std::uint32_t) * kArgsHeaderWords;
			DX::ThrowIfFailed(device->CreateBuffer(&desc, nullptr, resources->readback.put()));
			cs::render::annotation::SetName(resources->readback.get(), "Skylighting/OccluderBatch.Readback");

			D3D11_BUFFER_DESC bases{};
			bases.ByteWidth = sizeof(std::uint32_t) * kMaxBatchGroups;
			bases.Usage = D3D11_USAGE_DEFAULT;
			bases.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			bases.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			bases.StructureByteStride = sizeof(std::uint32_t);
			resources->groupBase = std::make_unique<cs::buffer::StructuredBuffer>(bases, kMaxBatchGroups);
			resources->groupBase->CreateSRV();
			resources->groupBase->SetName("Skylighting/OccluderBatch.GroupBase");

			g_pool.Create();
			return resources;
		}

		void EnsureChunkCapacity(Resources& a_resources, std::uint32_t a_count)
		{
			if (a_resources.chunks && a_resources.chunkCapacity >= a_count)
				return;
			std::uint32_t capacity = std::max<std::uint32_t>(a_resources.chunkCapacity, 4096);
			while (capacity < a_count)
				capacity *= 2;
			D3D11_BUFFER_DESC desc{};
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = sizeof(std::uint32_t) * 2;
			desc.ByteWidth = capacity * desc.StructureByteStride;
			a_resources.chunks = std::make_unique<cs::buffer::StructuredBuffer>(desc, capacity);
			a_resources.chunks->CreateSRV();
			a_resources.chunks->CreateUAV();
			a_resources.chunks->SetName("Skylighting/OccluderBatch.Chunks");
			a_resources.chunkCapacity = capacity;
		}

	}

	BatchStats& GetBatchStats() noexcept
	{
		return g_stats;
	}

	BatchOutcome ClassifyBatchable(
		const RE::BSLightingShaderProperty& a_property,
		RE::BSGeometry& a_geometry,
		std::uint32_t a_technique)
	{
		BatchOutcome outcome;
		const auto fallback = [&](BatchFallback a_reason) {
			outcome.fallback = a_reason;
			return outcome;
		};
		if (const auto unbatchable = a_technique & ~(kBatchableTechnique | kAlphaTechnique))
			return fallback(UnbatchableReason(unbatchable));
		if (a_property.flags.any(ShaderFlag::kVATSTarget))
			return fallback(BatchFallback::kVatsTarget);
		// The engine builds no draw for animated properties; neither do we.
		const auto* alpha = a_geometry.GetAlphaProperty();
		if (a_property.controllers || (alpha && alpha->controllers))
			return fallback(BatchFallback::kAnimated);

		const bool merge = (a_technique & kMergeTechnique) == kMergeTechnique;
		auto* shape = static_cast<RE::BSTriShape*>(&a_geometry);
		auto* renderer = static_cast<RE::BSGraphics::TriShape*>(a_geometry.rendererData);
		if (!renderer)
			return fallback(BatchFallback::kRendererData);
		if (!Ready(renderer->vertexBuffer) || !Ready(renderer->indexBuffer))
			return fallback(BatchFallback::kBufferNotReady);

		auto& record = outcome.record;
		std::uint32_t indexCount = 0;
		RE::BSMergeInstancedTriShape* merged = nullptr;
		if (merge) {
			merged = a_geometry.IsBSMergeInstancedTriShape();
			if (!merged)
				return fallback(BatchFallback::kMergeShape);
			// The engine reads the LOD bands only for type 5, else numTriangles.
			indexCount = (a_geometry.type == kMeshLODType ? a_geometry.GetRenderableTris(kDefaultLodMode) : shape->numTriangles) * 3;
		} else if (a_geometry.type == kPlainType) {
			indexCount = shape->numTriangles * 3;
		} else if (a_geometry.type == kMeshLODType && IsMeshLOD(a_geometry)) {
			indexCount = a_geometry.GetRenderableTris(kDefaultLodMode) * 3;
		} else {
			return fallback(BatchFallback::kGeometryType);
		}
		if (indexCount == 0)
			return fallback(BatchFallback::kNoIndices);

		const int vertexHeap = g_heaps.Slot(*renderer->vertexBuffer);
		const int indexHeap = g_heaps.Slot(*renderer->indexBuffer);
		if (vertexHeap < 0 || indexHeap < 0)
			return fallback(BatchFallback::kHeapView);
		record.heaps = static_cast<std::uint32_t>(vertexHeap) | static_cast<std::uint32_t>(indexHeap) << 4;
		record.vertexOffset = renderer->vertexBuffer->dataOffset;
		record.indexOffset = renderer->indexBuffer->dataOffset;
		record.indexCount = indexCount;

		if (merge) {
			auto* slots = merged->shapeIdLookupTable;
			auto* instances = merged->shapeDataBuffer;
			if (!Ready(slots) || !instances || !instances->buffer || Load(instances->pendingRequests.load_unchecked()) != 0)
				return fallback(BatchFallback::kStructuredNotReady);
			const int slotHeap = g_heaps.Slot(*slots);
			if (slotHeap < 0)
				return fallback(BatchFallback::kHeapView);
			outcome.instances = reinterpret_cast<ID3D11Buffer*>(instances->buffer);
			record.heaps |= static_cast<std::uint32_t>(slotHeap) << 8;
			record.slotOffset = slots->dataOffset;
			record.stride = merged->vertexStride;
			record.trianglesPerSlot = merged->trianglesPerSlot;
		} else {
			auto& desc = renderer->vertexDesc;
			record.stride = desc.GetSize();
			// Exactly one of the vertex and full-precision bits means half floats.
			using Vertex = RE::BSGraphics::Vertex;
			if (desc.HasFlag(Vertex::VF_VERTEX) != desc.HasFlag(Vertex::VF_FULLPREC))
				record.heaps |= kHalfPosition;
		}

		FillWorld(record, a_geometry.world);
		outcome.batchClass = merge ? BatchClass::kMergeInstanced : BatchClass::kPlain;
		outcome.twoSided = a_property.flags.any(ShaderFlag::kTwoSided);
		if (!(a_technique & kAlphaTechnique))
			return outcome;

		// Utility alpha test: diffuse alpha times vertex alpha squared vs a reference.
		const auto* material = static_cast<const RE::BSLightingShaderMaterialBase*>(a_property.material);
		const auto* diffuse = material ? material->diffuseTexture.get() : nullptr;
		const auto* texture = diffuse ? diffuse->rendererTexture : nullptr;
		if (!texture || !texture->srView || !alpha)
			return fallback(BatchFallback::kTextureNotReady);
		// SetupMaterial reads one of two UV transforms; equal ones make it moot.
		const auto& offsets = material->texCoordOffset;
		const auto& scales = material->texCoordScale;
		if (offsets[0].x != offsets[1].x || offsets[0].y != offsets[1].y || scales[0].x != scales[1].x || scales[0].y != scales[1].y)
			return fallback(BatchFallback::kUvAnimated);
		using Vertex = RE::BSGraphics::Vertex;
		const auto& geometryDesc = merge ? a_geometry.vertexDesc : renderer->vertexDesc;
		if (!geometryDesc.HasFlag(Vertex::VF_UV))
			return fallback(BatchFallback::kNoTexCoord);

		auto& state = outcome.alpha.emplace();
		state.key = { .texture = texture, .address = material->textureClampMode, .twoSided = outcome.twoSided, .merge = merge };
		auto& inputs = state.record;
		inputs.uvTransform[0] = offsets[0].x;
		inputs.uvTransform[1] = offsets[0].y;
		inputs.uvTransform[2] = scales[0].x;
		inputs.uvTransform[3] = scales[0].y;
		// SetupGeometry: blended tests near-opaque, else threshold/255 plus a bias.
		if (alpha->GetAlphaBlending()) {
			inputs.alphaRef = kBlendedRef;
		} else {
			const auto threshold = static_cast<std::uint8_t>(alpha->alphaTestRef);
			float ref = static_cast<float>(threshold) * kRefScale;
			ref = ref + kRefBias;
			if (threshold == 4)
				ref = ref + kRefScale;
			inputs.alphaRef = ref;
		}
		const bool vertexColor = a_technique & std::to_underlying(Flag::kVertexColors);
		inputs.flags = vertexColor ? kAlphaVertexColor : 0;
		if (merge) {
			inputs.uvOffset = merged->vsAttributeOffsets[2];
			inputs.colorOffset = merged->vsAttributeOffsets[3];
		} else {
			inputs.uvOffset = geometryDesc.GetAttributeOffset(Vertex::VA_TEXCOORD0);
			inputs.colorOffset = geometryDesc.GetAttributeOffset(Vertex::VA_COLOR);
		}
		outcome.batchClass = BatchClass::kAlpha;
		return outcome;
	}

	std::optional<std::uint32_t> AcquireBatchInstances(ID3D11Buffer* a_source)
	{
		return g_pool.Acquire(a_source);
	}

	void ReleaseBatchInstances(ID3D11Buffer* a_source)
	{
		g_pool.Release(a_source);
	}

	std::uint32_t BatchClassMask() noexcept
	{
		return g_classMask.load(std::memory_order_relaxed);
	}

	bool ValidatingBatch() noexcept
	{
		return g_validating.load(std::memory_order_relaxed);
	}

	void BeginValidationCapture(std::uint32_t a_mask) noexcept
	{
		g_classMask.store(a_mask, std::memory_order_relaxed);
		g_validating.store(true, std::memory_order_relaxed);
	}

	void EndValidationCapture() noexcept
	{
		g_classMask.store(~0u, std::memory_order_relaxed);
		g_validating.store(false, std::memory_order_relaxed);
	}

	void CreateOccluderBatchResources()
	{
		try {
			g_resources = CreateResources();
		} catch (const std::exception& error) {
			L->error("occluder batch resources failed: {}", error.what());
		}
		if (!g_resources) {
			L->error("occluder batch disabled: its shaders or buffers could not be created");
			return;
		}
		L->info("occluder batch ready: instance pool {} records", kPoolRecords);
	}

	bool OccluderBatchReady() noexcept
	{
		return g_resources != nullptr;
	}

	BatchRecorded ReadBatchRecorded()
	{
		auto* context = GetImmediateContext();
		if (!g_resources || !context || !std::exchange(g_resources->readbackPending, false))
			return {};
		D3D11_MAPPED_SUBRESOURCE mapped{};
		if (FAILED(context->Map(g_resources->readback.get(), 0, D3D11_MAP_READ, 0, &mapped)))
			return {};
		const auto* survivors = static_cast<const std::uint32_t*>(mapped.pData);
		const BatchRecorded recorded{ .plain = survivors[0], .mergeInstanced = survivors[1], .alpha = survivors[2] };
		context->Unmap(g_resources->readback.get(), 0);
		return recorded;
	}

	void DrawOccluderBatch(
		ID3D11DepthStencilView* a_target,
		std::uint32_t a_extent,
		const OrthoFrustum& a_frustum,
		float a_bottom,
		OccluderRecordTable& a_records,
		std::span<const BatchAlphaGroup> a_alphaGroups)
	{
		auto* context = GetImmediateContext();
		auto* engineContext = GetActiveContext();
		if (!g_resources || !context || !engineContext || !engineContext->perFrameConstantBuffer || !a_records.Used())
			return;
		auto& resources = *g_resources;

		const ScopedCaptureTimer timer{ GetCaptureTimings().batch };
		const cs::render::annotation::ScopedEvent event{ "Skylighting::OccluderBatch" };
		std::optional<ScopedCaptureTimer> cullTimer;
		cullTimer.emplace(GetCaptureTimings().cull);
		g_pool.Flush(context);
		a_records.Flush(context);

		// Each group appends into its own range, sized for all its resident records.
		const auto groupChunks = a_records.GroupChunks();
		const auto groups = static_cast<std::uint32_t>(groupChunks.size());
		std::vector<std::uint32_t> groupBase(groups);
		std::uint32_t chunks = 0;
		for (std::uint32_t group = 0; group < groups; ++group) {
			groupBase[group] = chunks;
			chunks += groupChunks[group];
		}
		if (!chunks)
			return;
		EnsureChunkCapacity(resources, chunks);
		const D3D11_BOX baseBox{ 0, 0, 0, groups * static_cast<UINT>(sizeof(std::uint32_t)), 1, 1 };
		context->UpdateSubresource(resources.groupBase->Resource(), 0, &baseBox, groupBase.data(), 0, 0);

		CullConstants cull{};
		const auto copy = [](float (&a_out)[4], const OrthoFrustum::Vec& a_in) { a_out[0] = a_in[0], a_out[1] = a_in[1], a_out[2] = a_in[2]; };
		copy(cull.origin, a_frustum.origin);
		copy(cull.depthAxis, a_frustum.depthAxis);
		copy(cull.upAxis, a_frustum.upAxis);
		copy(cull.rightAxis, a_frustum.rightAxis);
		const float extents[4]{ a_frustum.left, a_frustum.right, a_frustum.top, a_frustum.bottom };
		std::ranges::copy(extents, cull.extents);
		const float range[4]{ a_frustum.nearPlane, a_frustum.farPlane, a_bottom, 0.0f };
		std::ranges::copy(range, cull.range);
		cull.counts[0] = a_records.Slots();
		cull.counts[1] = BatchClassMask();
		resources.cullConstants->Update(cull);

		std::vector<std::uint32_t> args(kArgsHeaderWords + groups * 4, 0);
		for (std::uint32_t group = 0; group < groups; ++group)
			args[kArgsHeaderWords + group * 4] = kBatchChunkIndices;
		const D3D11_BOX argsBox{ 0, 0, 0, static_cast<UINT>(args.size() * sizeof(std::uint32_t)), 1, 1 };
		context->UpdateSubresource(resources.args.get(), 0, &argsBox, args.data(), 0, 0);

		const cs::render::ScopedContextState state{ context, resources.state.get() };
		if (!state.IsActive())
			return;
		{
			ID3D11ShaderResourceView* inputs[]{ a_records.CullView(), resources.groupBase->SRV() };
			ID3D11UnorderedAccessView* uavs[]{ resources.argsView.get(), resources.chunks->UAV() };
			ID3D11Buffer* constants[]{ resources.cullConstants->CB() };
			context->CSSetShader(resources.cull.get(), nullptr, 0);
			context->CSSetShaderResources(0, 2, inputs);
			context->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
			context->CSSetConstantBuffers(0, 1, constants);
			context->Dispatch((a_records.Slots() + kCullThreads - 1) / kCullThreads, 1, 1);
			ID3D11UnorderedAccessView* const none[2]{};
			context->CSSetUnorderedAccessViews(0, 2, none, nullptr);
		}
		if (ValidatingBatch()) {
			const D3D11_BOX header{ 0, 0, 0, kArgsHeaderWords * sizeof(std::uint32_t), 1, 1 };
			context->CopySubresourceRegion(resources.readback.get(), 0, 0, 0, 0, resources.args.get(), 0, &header);
			resources.readbackPending = true;
		}
		cullTimer.reset();

		std::array<ID3D11ShaderResourceView*, kShaderResourceCount> views{};
		g_heaps.Bind(views);
		views[8] = g_pool.View();
		views[9] = resources.chunks->SRV();
		views[10] = a_records.RecordView();
		views[kAlphaRecordSlot] = a_records.AlphaView();
		context->VSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
		// The per-frame buffer still holds the occlusion camera.
		ID3D11Buffer* constants[]{ resources.drawConstants->CB(), reinterpret_cast<ID3D11Buffer*>(engineContext->perFrameConstantBuffer) };
		context->VSSetConstantBuffers(0, 1, &constants[0]);
		context->VSSetConstantBuffers(12, 1, &constants[1]);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		context->PSSetShader(nullptr, nullptr, 0);
		const D3D11_VIEWPORT viewport{ 0, 0, static_cast<float>(a_extent), static_cast<float>(a_extent), 0, 1 };
		context->RSSetViewports(1, &viewport);
		context->OMSetDepthStencilState(resources.depth.get(), 0);
		context->OMSetRenderTargets(0, nullptr, a_target);

		const auto draw = [&](std::uint32_t a_group, bool a_merge, bool a_alpha, bool a_twoSided) {
			const std::uint32_t drawConstants[4]{ groupBase[a_group], 0, 0, 0 };
			resources.drawConstants->Update(drawConstants, sizeof(drawConstants));
			context->VSSetShader(resources.shaders[a_merge][a_alpha].get(), nullptr, 0);
			context->RSSetState((a_twoSided ? resources.cullNone : resources.cullBack).get());
			context->DrawInstancedIndirect(resources.args.get(), (kArgsHeaderWords + a_group * 4) * sizeof(std::uint32_t));
			g_stats.draws.fetch_add(1, std::memory_order_relaxed);
		};
		for (std::uint32_t group = 0; group < std::min(groups, kOpaqueGroupCount); ++group) {
			const auto batchClass = group / 2;
			if (groupChunks[group] && BatchClassMask() & 1u << batchClass)
				draw(group, batchClass == static_cast<std::uint32_t>(BatchClass::kMergeInstanced), false, group & 1);
		}
		if (!(BatchClassMask() & 1u << static_cast<unsigned>(BatchClass::kAlpha)))
			return;

		// The engine's own texture view and sampler; the cull fills the args.
		context->PSSetShader(resources.alpha.get(), nullptr, 0);
		auto& samplers = RE::BSGraphics::GetSamplerStateTable();
		std::uint32_t drawn = 0;
		for (const auto& group : a_alphaGroups) {
			const auto& bound = group.bound;
			if (!groupChunks[group.id] || bound.center.z + bound.fRadius < a_bottom || BoundOutside(a_frustum, bound))
				continue;
			const auto& key = group.key;
			auto* view = reinterpret_cast<ID3D11ShaderResourceView*>(key.texture->srView);
			if (!view)
				continue;
			auto* sampler = reinterpret_cast<ID3D11SamplerState*>(
				samplers[std::to_underlying(key.address)][std::to_underlying(kAlphaFilter)][std::min<std::uint32_t>(key.texture->minLOD, 15)]);
			context->PSSetShaderResources(0, 1, &view);
			context->PSSetSamplers(0, 1, &sampler);
			draw(group.id, key.merge, true, key.twoSided);
			++drawn;
		}
		g_stats.alphaGroupsDrawn.store(drawn, std::memory_order_relaxed);
	}
}
