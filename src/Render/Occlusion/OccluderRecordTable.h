#pragma once

#include "Render/Occlusion/OccluderBatch.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace cs::buffer
{
	class StructuredBuffer;
}

namespace cs::engine
{
	// Mirrors OccluderCullCS.hlsl Entry: one per record slot.
	struct BatchCullEntry
	{
		RE::NiBound bound{};
		// Draw group in bits 0-11, chunk count above; 0 marks a free slot.
		std::uint32_t packed = 0;
	};
	static_assert(sizeof(BatchCullEntry) == 20);

	// Persistent GPU records and cull entries by slot; render thread only.
	class OccluderRecordTable
	{
	public:
		OccluderRecordTable();
		~OccluderRecordTable();

		// a_alpha is null for opaque records.
		[[nodiscard]] std::uint32_t Allocate(const BatchRecord& a_record, const BatchAlphaRecord* a_alpha, const RE::NiBound& a_bound, std::uint32_t a_group);
		// Same group; the record, alpha inputs and bound may change.
		void Write(std::uint32_t a_slot, const BatchRecord& a_record, const BatchAlphaRecord* a_alpha, const RE::NiBound& a_bound);
		void Release(std::uint32_t a_slot);

		// Uploads the runs of slots written since the last flush.
		void Flush(ID3D11DeviceContext* a_context);
		[[nodiscard]] ID3D11ShaderResourceView* RecordView() const;
		[[nodiscard]] ID3D11ShaderResourceView* AlphaView() const;
		[[nodiscard]] ID3D11ShaderResourceView* CullView() const;
		// Slots the cull dispatch covers, free ones included.
		[[nodiscard]] std::uint32_t Slots() const noexcept { return static_cast<std::uint32_t>(_records.size()); }
		[[nodiscard]] std::uint32_t Used() const noexcept { return static_cast<std::uint32_t>(_records.size() - _free.size()); }
		// Chunks of each group's resident records: the most a cull can append.
		[[nodiscard]] std::span<const std::uint32_t> GroupChunks() const noexcept { return _groupChunks; }

	private:
		void Store(std::uint32_t a_slot, const BatchRecord& a_record, const BatchAlphaRecord* a_alpha, const RE::NiBound& a_bound, std::uint32_t a_group);
		void MarkDirty(std::uint32_t a_slot) noexcept;

		std::vector<BatchRecord> _records;
		std::vector<BatchAlphaRecord> _alpha;
		std::vector<BatchCullEntry> _cull;
		std::vector<std::uint32_t> _free;
		std::vector<std::uint32_t> _groupChunks;
		// Slots written since the last flush, once each; the flag dedupes.
		std::vector<std::uint32_t> _dirty;
		std::vector<bool> _dirtyFlag;
		std::unique_ptr<cs::buffer::StructuredBuffer> _recordBuffer;
		std::unique_ptr<cs::buffer::StructuredBuffer> _alphaBuffer;
		std::unique_ptr<cs::buffer::StructuredBuffer> _cullBuffer;
		std::uint32_t _capacity = 0;
	};
}
