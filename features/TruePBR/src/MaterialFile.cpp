#include "MaterialFile.h"

#include "Format/PbrJson.h"
#include "Format/PbrValidation.h"
#include "Materials/MaterialFile.h"

namespace cs::features::true_pbr
{
	std::expected<void, std::string> SaveMaterialFile(const std::string& a_canonicalName, const PbrMaterial& a_loaded, const PbrMaterial& a_edited)
	{
		const auto path = "Data\\" + a_canonicalName;
		const auto text = materials::ReadMaterialFile(path);
		if (!text)
			return std::unexpected("the file no longer exists");
		if (!*text)
			return std::unexpected(text->error());
		const auto edited = EncodeJsonMaterial(**text, a_loaded, a_edited);
		if (!edited)
			return std::unexpected(edited.error());

		// The author may have broken the file since the load.
		auto written = std::move((*DecodeJsonMaterial(*edited, {}))->material);
		if (const auto validation = Normalize(written); !validation.errors.empty())
			return std::unexpected(validation.errors.front());

		return materials::WriteMaterialFile(path, *edited);
	}
}
