#include "Render/Occlusion/OccluderRecordTable.h"

#include "Utils/CSBuffer.h"

#include <d3d11.h>

#include <algorithm>
#include <bit>
#include <string_view>

namespace cs::engine
{
	namespace
	{
		constexpr std::uint32_t kMinCapacity = 16384;
		// Clean slots a run may bridge rather than start another upload.
		constexpr std::uint32_t kRunGap = 32;
		constexpr std::uint32_t kGroupBits = 12;
		constexpr std::uint32_t kGroupMask = (1u << kGroupBits) - 1;
		static_assert(kMaxBatchGroups == 1u << kGroupBits);

		[[nodiscard]] std::uint32_t ChunkCount(const BatchRecord& a_record) noexcept
		{
			return (a_record.indexCount + kBatchChunkIndices - 1) / kBatchChunkIndices;
		}

		[[nodiscard]] std::unique_ptr<cs::buffer::StructuredBuffer> CreateTable(std::uint32_t a_stride, std::uint32_t a_capacity, std::string_view a_name)
		{
			D3D11_BUFFER_DESC desc{};
			desc.ByteWidth = a_capacity * a_stride;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = a_stride;
			auto buffer = std::make_unique<cs::buffer::StructuredBuffer>(desc, a_capacity);
			buffer->CreateSRV();
			buffer->SetName(a_name);
			return buffer;
		}

		template <class T>
		void Upload(ID3D11DeviceContext* a_context, cs::buffer::StructuredBuffer& a_buffer, const std::vector<T>& a_shadow, std::uint32_t a_begin, std::uint32_t a_end)
		{
			const D3D11_BOX box{ a_begin * static_cast<UINT>(sizeof(T)), 0, 0, a_end * static_cast<UINT>(sizeof(T)), 1, 1 };
			a_context->UpdateSubresource(a_buffer.Resource(), 0, &box, a_shadow.data() + a_begin, 0, 0);
		}
	}

	OccluderRecordTable::OccluderRecordTable() = default;
	OccluderRecordTable::~OccluderRecordTable() = default;

	std::uint32_t OccluderRecordTable::Allocate(const BatchRecord& a_record, const BatchAlphaRecord* a_alpha, const RE::NiBound& a_bound, std::uint32_t a_group)
	{
		std::uint32_t slot;
		if (_free.empty()) {
			slot = static_cast<std::uint32_t>(_records.size());
			_records.emplace_back();
			_alpha.emplace_back();
			_cull.emplace_back();
			_dirtyFlag.push_back(false);
		} else {
			slot = _free.back();
			_free.pop_back();
		}
		Store(slot, a_record, a_alpha, a_bound, a_group);
		return slot;
	}

	void OccluderRecordTable::Write(std::uint32_t a_slot, const BatchRecord& a_record, const BatchAlphaRecord* a_alpha, const RE::NiBound& a_bound)
	{
		const auto group = _cull[a_slot].packed & kGroupMask;
		_groupChunks[group] -= _cull[a_slot].packed >> kGroupBits;
		Store(a_slot, a_record, a_alpha, a_bound, group);
	}

	void OccluderRecordTable::Release(std::uint32_t a_slot)
	{
		auto& entry = _cull[a_slot];
		_groupChunks[entry.packed & kGroupMask] -= entry.packed >> kGroupBits;
		entry.packed = 0;
		MarkDirty(a_slot);
		_free.push_back(a_slot);
	}

	void OccluderRecordTable::Store(std::uint32_t a_slot, const BatchRecord& a_record, const BatchAlphaRecord* a_alpha, const RE::NiBound& a_bound, std::uint32_t a_group)
	{
		const auto chunks = ChunkCount(a_record);
		if (a_group >= _groupChunks.size())
			_groupChunks.resize(a_group + 1, 0);
		_records[a_slot] = a_record;
		_alpha[a_slot] = a_alpha ? *a_alpha : BatchAlphaRecord{};
		_cull[a_slot] = { a_bound, chunks << kGroupBits | a_group };
		_groupChunks[a_group] += chunks;
		MarkDirty(a_slot);
	}

	void OccluderRecordTable::MarkDirty(std::uint32_t a_slot) noexcept
	{
		if (!_dirtyFlag[a_slot]) {
			_dirtyFlag[a_slot] = true;
			_dirty.push_back(a_slot);
		}
	}

	void OccluderRecordTable::Flush(ID3D11DeviceContext* a_context)
	{
		const auto size = Slots();
		const auto upload = [&](std::uint32_t a_begin, std::uint32_t a_end) {
			Upload(a_context, *_recordBuffer, _records, a_begin, a_end);
			Upload(a_context, *_alphaBuffer, _alpha, a_begin, a_end);
			Upload(a_context, *_cullBuffer, _cull, a_begin, a_end);
		};
		if (size > _capacity) {
			_capacity = std::max(kMinCapacity, std::bit_ceil(size));
			_recordBuffer = CreateTable(sizeof(BatchRecord), _capacity, "Skylighting/OccluderScene.Records");
			_alphaBuffer = CreateTable(sizeof(BatchAlphaRecord), _capacity, "Skylighting/OccluderScene.Alpha");
			_cullBuffer = CreateTable(sizeof(BatchCullEntry), _capacity, "Skylighting/OccluderScene.Bounds");
			for (const auto slot : _dirty)
				_dirtyFlag[slot] = false;
			_dirty.clear();
			if (size)
				upload(0, size);
			return;
		}
		if (_dirty.empty())
			return;
		// Scattered writes go up as short runs, not one lowest-to-highest span.
		std::ranges::sort(_dirty);
		std::uint32_t begin = _dirty.front();
		std::uint32_t end = begin + 1;
		for (const auto slot : _dirty) {
			_dirtyFlag[slot] = false;
			if (slot > end + kRunGap) {
				upload(begin, end);
				begin = slot;
			}
			end = slot + 1;
		}
		upload(begin, end);
		_dirty.clear();
	}

	ID3D11ShaderResourceView* OccluderRecordTable::RecordView() const
	{
		return _recordBuffer ? _recordBuffer->SRV() : nullptr;
	}

	ID3D11ShaderResourceView* OccluderRecordTable::AlphaView() const
	{
		return _alphaBuffer ? _alphaBuffer->SRV() : nullptr;
	}

	ID3D11ShaderResourceView* OccluderRecordTable::CullView() const
	{
		return _cullBuffer ? _cullBuffer->SRV() : nullptr;
	}
}
