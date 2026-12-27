#pragma once

#include "../Shaders/FO4/TruePBR/Record.h"
#include "MaterialRegistry.h"

#include <memory>
#include <set>
#include <unordered_map>

struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace cs::buffer
{
	class StructuredBuffer;
}

namespace cs::features::true_pbr
{
	// GPU mirror of the registry, indexed by record id. Render thread only.
	class RecordTable
	{
	public:
		RecordTable();
		~RecordTable();

		// Throws when the device cannot create the buffer.
		void Create();
		// Appends the records published since the last call and rewrites edited rows.
		void Upload(ID3D11DeviceContext* a_context);
		[[nodiscard]] ID3D11ShaderResourceView* SRV() const noexcept;

		// The material as shaded: its edit, else the record. Null for unpublished ids.
		[[nodiscard]] const PbrMaterial* Material(RecordId a_id) const;
		// Draws hold the id alone, so the next upload changes them all.
		void Edit(RecordId a_id, PbrMaterial a_material);

	private:
		void UploadRows(ID3D11DeviceContext* a_context, std::size_t a_first, std::size_t a_last);

		std::unique_ptr<buffer::StructuredBuffer> _buffer;
		std::size_t _uploaded = 0;
		std::unordered_map<RecordId, PbrMaterial> _edits;
		std::set<RecordId> _dirty;
	};

	[[nodiscard]] TruePBRRecord::Row MakeRecordRow(const PbrMaterial& a_material) noexcept;
}
