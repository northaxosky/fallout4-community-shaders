#pragma once

#include "Materials/MaterialRegistry.h"
#include "Utils/CSBuffer.h"

#include <d3d11.h>

#include <functional>
#include <memory>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cs::materials
{
	// GPU mirror of a registry; row 0 is a_baseId. Render thread only.
	template <class Material, class Row>
	class RecordTable
	{
	public:
		// The material is null for a row without a record.
		using MakeRow = std::function<Row(RecordId, const Material*)>;

		RecordTable(const MaterialRegistry<Material>& a_registry, RecordId a_baseId, MakeRow a_makeRow) :
			_registry(a_registry), _baseId(a_baseId), _makeRow(std::move(a_makeRow))
		{}

		// Throws when the device cannot create the buffer.
		void Create(std::string_view a_name, std::uint32_t a_rows)
		{
			_buffer = std::make_unique<buffer::StructuredBuffer>(buffer::StructuredBufferDesc<Row>(a_rows, false), a_rows);
			_buffer->CreateSRV();
			_buffer->SetName(a_name);
			_uploaded = 0;
		}

		// Appends the records published since the last call and rewrites marked rows.
		void Upload(ID3D11DeviceContext* a_context)
		{
			if (!_buffer || !a_context)
				return;
			const auto count = _registry.IdCount();
			while (_uploaded < count) {
				const std::size_t first = _registry.IdAt(_uploaded);
				std::size_t run = 1;
				while (_uploaded + run < count && _registry.IdAt(_uploaded + run) == first + run)
					++run;
				UploadRows(a_context, first, run);
				_uploaded += run;
			}
			for (const auto id : _dirty)
				UploadRows(a_context, id, 1);
			_dirty.clear();
		}

		void MarkRow(RecordId a_id)
		{
			_dirty.insert(a_id);
			if (const auto* record = _registry.Get(a_id); record && record->movedFrom != 0)
				_dirty.insert({ record->id, record->movedFrom });
		}

		void MarkAll() noexcept { _uploaded = 0; }

		[[nodiscard]] ID3D11ShaderResourceView* SRV() const noexcept { return _buffer ? _buffer->SRV() : nullptr; }

		// The material as shaded: its edit, else the record. Null for unpublished ids.
		[[nodiscard]] const Material* Shaded(RecordId a_id) const
		{
			const auto* record = _registry.Get(a_id);
			if (!record)
				return nullptr;
			// An edit made before the record moved is under its old id.
			for (const auto id : { record->id, record->movedFrom }) {
				if (const auto edit = _edits.find(id); edit != _edits.end())
					return &edit->second;
			}
			return &record->material;
		}

		// Draws hold the id alone, so the next upload changes them all.
		void Edit(RecordId a_id, Material a_material)
		{
			_edits.insert_or_assign(a_id, std::move(a_material));
			MarkRow(a_id);
		}

		void DropEdits()
		{
			for (const auto& [id, material] : _edits)
				MarkRow(id);
			_edits.clear();
		}

	private:
		void UploadRows(ID3D11DeviceContext* a_context, std::size_t a_first, std::size_t a_count)
		{
			if (a_count == 0)
				return;
			std::vector<Row> rows;
			rows.reserve(a_count);
			for (auto id = a_first; id < a_first + a_count; ++id)
				rows.push_back(_makeRow(static_cast<RecordId>(id), Shaded(static_cast<RecordId>(id))));
			const D3D11_BOX box{
				.left = static_cast<UINT>((a_first - _baseId) * sizeof(Row)),
				.top = 0,
				.front = 0,
				.right = static_cast<UINT>((a_first - _baseId + a_count) * sizeof(Row)),
				.bottom = 1,
				.back = 1
			};
			a_context->UpdateSubresource(_buffer->Resource(), 0, &box, rows.data(), 0, 0);
		}

		const MaterialRegistry<Material>& _registry;
		const RecordId _baseId;
		MakeRow _makeRow;
		std::unique_ptr<buffer::StructuredBuffer> _buffer;
		std::size_t _uploaded = 0;
		std::unordered_map<RecordId, Material> _edits;
		std::set<RecordId> _dirty;
	};
}
