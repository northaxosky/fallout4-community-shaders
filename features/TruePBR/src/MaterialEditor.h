#pragma once

#include "MaterialRegistry.h"

#include <string>

namespace cs::features::true_pbr
{
	class RecordTable;

	// Upstream's texture set editor over every loaded material file.
	class MaterialEditor
	{
	public:
		void Draw(RecordTable& a_records);

	private:
		void DrawMaterialPick();
		void Save(const MaterialRecord& a_record, const PbrMaterial& a_material);

		RecordId _selected = 0;
		std::string _search;
	};
}
