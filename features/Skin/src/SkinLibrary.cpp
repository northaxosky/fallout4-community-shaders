#include "SkinLibrary.h"

#include "Log.h"
#include "Materials/MaterialFile.h"
#include "Render/Engine.h"
#include "Render/PrepassLane.h"

#include "RE/B/BSShaderManager.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cs::features::skin
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skin");

		constexpr std::size_t kMaxFileSize = 1024 * 1024;

		std::string DataPath(const std::string& a_name)
		{
			return "Data\\" + a_name;
		}

		// A two-channel map has no roughness set or wetness mask to give.
		bool HasFourChannels(const RE::NiTexture& a_texture)
		{
			auto* view = a_texture.rendererTexture ? reinterpret_cast<ID3D11ShaderResourceView*>(a_texture.rendererTexture->srView) : nullptr;
			if (!view)
				return true;
			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			view->GetDesc(&desc);
			return desc.Format != DXGI_FORMAT_BC5_UNORM && desc.Format != DXGI_FORMAT_BC5_SNORM;
		}

		RE::NiPointer<RE::NiTexture> LoadTexture(const std::string& a_name, const Material& a_material, std::size_t a_index)
		{
			const auto& path = a_material.textures[a_index];
			if (!path || path->empty())
				return nullptr;
			RE::NiPointer<RE::NiTexture> texture;
			RE::BSShaderManager::GetTexture(path->c_str(), true, texture, false, false, false);
			if (!texture || engine::IsEngineDefaultTexture(texture.get())) {
				L->warn("Skin material '{}': the {} texture '{}' did not load; it renders without it.", a_name, kTextureNames[a_index], *path);
				return nullptr;
			}
			const bool needsAlpha = a_index == static_cast<std::size_t>(MaterialTexture::kControls) || a_index == static_cast<std::size_t>(MaterialTexture::kWet);
			if (needsAlpha && !HasFourChannels(*texture)) {
				L->warn("Skin material '{}': the {} texture '{}' is BC5, which only the detail texture may use; it renders without it.", a_name, kTextureNames[a_index], *path);
				return nullptr;
			}
			return texture;
		}

		MaterialTextures LoadTextures(const std::string& a_name, const Material& a_material)
		{
			MaterialTextures textures;
			for (std::size_t i = 0; i < kTextureCount; ++i)
				textures[i] = LoadTexture(a_name, a_material, i);
			return textures;
		}
	}

	SkinLibrary::SkinLibrary(std::function<render::SkinData(const Settings&)> a_pack, const Settings& a_common) :
		_registry(PrepassRecordId::SkinFirst, PrepassRecordId::SkinLast),
		_rows(_registry, PrepassRecordId::SkinFirst, [pack = std::move(a_pack), &a_common](RecordId, const Material* a_material) {
			return pack(a_material ? a_material->Over(a_common) : a_common);
		})
	{}

	SurfaceMaterial SkinLibrary::Find(const std::string& a_name)
	{
		const auto [entry, added] = _files.try_emplace(a_name);
		if (added)
			entry->second = Load(entry->first);
		return entry->second;
	}

	SurfaceMaterial SkinLibrary::Load(const std::string& a_name)
	{
		const auto text = materials::ReadMaterialFile(DataPath(a_name));
		if (!text)
			return {};
		auto material = !*text                         ? std::unexpected(text->error()) :
		                (*text)->size() > kMaxFileSize ? std::unexpected(std::string("the file is larger than 1 MiB")) :
		                                                 ParseMaterial(**text);
		if (!material) {
			++_rejected;
			L->warn("Skin material '{}' is not applied: {}", a_name, material.error());
			return {};
		}
		// An empty file overrides nothing, so the diffuse file may still apply.
		if (material->Empty())
			return {};
		SurfaceMaterial result{ .textures = LoadTextures(a_name, *material) };
		const auto published = _registry.Publish(a_name, *material);
		if (!published.record) {
			L->warn("Skin material '{}' is not applied: the material record table is full", a_name);
			return {};
		}
		result.id = published.record->id;
		if (published.outcome == materials::IngestOutcome::kChangedOnDisk) {
			_registry.Replace(result.id, std::move(*material));
			_rows.MarkRow(result.id);
		}
		L->debug("Skin material '{}' is record {}.", a_name, result.id);
		return result;
	}

	SurfaceMaterial SkinLibrary::Compose(const std::string& a_name, const SurfaceMaterial& a_file, const Character& a_character)
	{
		const auto entry = a_character.materials.find(a_name);
		if (a_character.all.Empty() && entry == a_character.materials.end())
			return a_file;
		const auto* file = _rows.Shaded(a_file.id);
		auto material = (file ? *file : Material{}).With(a_character.all);
		if (entry != a_character.materials.end())
			material = material.With(entry->second);

		const auto name = std::format("{}{}{}", a_name, kCharacterMark, a_character.target);
		auto& composed = _composed[name];
		const auto* shaded = _rows.Shaded(composed.id);
		if (shaded && *shaded == material)
			return composed;
		if (!shaded || shaded->textures != material.textures)
			composed.textures = LoadTextures(name, material);
		const auto published = _registry.Publish(name, material);
		if (!published.record)
			return a_file;
		composed.id = published.record->id;
		if (*_rows.Shaded(composed.id) != material)
			_rows.Edit(composed.id, std::move(material));
		return composed;
	}

	void SkinLibrary::Reload()
	{
		_characters.Load();
		_composed.clear();
		_files.clear();
		_rejected = 0;
		_rows.DropEdits();
	}

	std::size_t SkinLibrary::FileCount() const
	{
		return std::ranges::count_if(_files, [](const auto& a_file) { return a_file.second.id != 0; });
	}

	std::expected<void, std::string> SkinLibrary::Save(const MaterialRecord& a_record, const Material& a_material)
	{
		const auto path = DataPath(a_record.name);
		const auto previous = materials::ReadMaterialFile(path);
		if (previous && !*previous)
			return std::unexpected(previous->error());
		const auto text = EncodeMaterial(previous ? std::string_view(**previous) : std::string_view(), a_material);
		if (!text)
			return std::unexpected(text.error());
		if (const auto written = materials::WriteMaterialFile(path, *text); !written)
			return written;
		_registry.Replace(a_record.id, a_material);
		return {};
	}
}
