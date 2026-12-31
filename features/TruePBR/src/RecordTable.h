#pragma once

#include "../Shaders/FO4/TruePBR/Record.h"
#include "MaterialRegistry.h"
#include "Materials/RecordTable.h"

namespace cs::features::true_pbr
{
	class RecordTable : public materials::RecordTable<PbrMaterial, TruePBRRecord::Row>
	{
	public:
		RecordTable();

		// Throws when the device cannot create the buffer.
		void Create();
	};

	[[nodiscard]] TruePBRRecord::Row MakeRecordRow(const PbrMaterial& a_material) noexcept;
}
