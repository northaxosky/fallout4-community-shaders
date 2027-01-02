#include "SkinLibrary.h"

#include "Log.h"
#include "Materials/MaterialFile.h"
#include "Render/Engine.h"
#include "Render/PrepassLane.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cs::features::skin
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skin");

		constexpr std::size_t kMaxFileSize = 1024 * 1024;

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

		RE::NiPointer<RE::NiTexture> LoadTexture(const std::string& a_name, const Material& a_material, std::size_t a_index, spdlog::level::level_enum a_level)
		{
			const auto& path = a_material.textures[a_index];
			if (!path || path->empty())
				return nullptr;
			auto texture = engine::LoadGameTexture(*path, false);
			if (!texture) {
				L->log(a_level, "Skin material '{}': the {} texture '{}' did not load; it renders without it.", a_name, kTextureNames[a_index], *path);
				return nullptr;
			}
			const bool needsAlpha = a_index == static_cast<std::size_t>(MaterialTexture::kControls) || a_index == static_cast<std::size_t>(MaterialTexture::kWet);
			if (needsAlpha && !HasFourChannels(*texture)) {
				L->log(a_level, "Skin material '{}': the {} texture '{}' is BC5, which only the detail texture may use; it renders without it.", a_name, kTextureNames[a_index], *path);
				return nullptr;
			}
			return texture;
		}

		std::shared_ptr<const MaterialTextures> LoadTextures(const std::string& a_name, const Material& a_material, spdlog::level::level_enum a_level)
		{
			auto textures = std::make_shared<MaterialTextures>();
			textures->paths = a_material.textures;
			for (std::size_t i = 0; i < kTextureCount; ++i)
				textures->loaded[i] = LoadTexture(a_name, a_material, i, a_level);
			return textures;
		}
	}

	SkinLibrary::SkinLibrary(std::function<render::SkinData(const Settings&)> a_pack, const Settings& a_common) :
		_registry(PrepassRecordId::SkinFirst, PrepassRecordId::SkinLast),
		_rows(_registry, PrepassRecordId::SkinFirst, [pack = std::move(a_pack), &a_common](RecordId, const Material* a_material) {
			return pack(a_material ? a_material->Over(a_common) : a_common);
		})
	{}

	RecordId SkinLibrary::Find(const std::string& a_name)
	{
		const auto [entry, added] = _files.try_emplace(a_name);
		if (added)
			entry->second = Load(entry->first);
		return entry->second;
	}

	SurfaceMaterial SkinLibrary::Show(RecordId a_id)
	{
		const auto* material = _rows.Shaded(a_id);
		if (!material)
			return {};
		const auto [entry, first] = _textures.try_emplace(a_id);
		auto textures = entry->second.lock();
		if (!textures || textures->paths != material->textures) {
			// A shape seen again loads them again; one warning is enough.
			textures = LoadTextures(_registry.Get(a_id)->name, *material, first ? spdlog::level::warn : spdlog::level::debug);
			entry->second = textures;
		}
		return { a_id, std::move(textures) };
	}

	RecordId SkinLibrary::Load(const std::string& a_name)
	{
		const auto text = materials::ReadMaterialFile(File(a_name));
		if (!text)
			return 0;
		auto material = !*text                         ? std::unexpected(text->error()) :
		                (*text)->size() > kMaxFileSize ? std::unexpected(std::string("the file is larger than 1 MiB")) :
		                                                 ParseMaterial(**text);
		if (!material) {
			++_rejected;
			L->warn("Skin material '{}' is not applied: {}", a_name, material.error());
			return 0;
		}
		// An empty file overrides nothing, so the diffuse file may still apply.
		if (material->Empty())
			return 0;
		return Publish(a_name, *std::move(material));
	}

	RecordId SkinLibrary::Publish(const std::string& a_name, Material a_material)
	{
		const auto published = _registry.Publish(a_name, a_material);
		if (!published.record) {
			L->warn("Skin material '{}' is not applied: the material record table is full", a_name);
			return 0;
		}
		const auto id = published.record->id;
		if (published.outcome == materials::IngestOutcome::kChangedOnDisk) {
			_registry.Replace(id, std::move(a_material));
			_rows.MarkRow(id);
		}
		L->debug("Skin material '{}' is record {}.", a_name, id);
		return id;
	}

	RecordId SkinLibrary::Compose(const std::string& a_name, RecordId a_file, const Character& a_character)
	{
		const auto entry = a_character.materials.find(a_name);
		if (a_character.all.Empty() && entry == a_character.materials.end())
			return a_file;
		const auto* file = _rows.Shaded(a_file);
		auto material = (file ? *file : Material{}).With(a_character.all);
		if (entry != a_character.materials.end())
			material = material.With(entry->second);

		const auto name = std::format("{}{}{}", a_name, kCharacterMark, a_character.target);
		auto& composed = _composed[name];
		const auto* shaded = _rows.Shaded(composed);
		if (shaded && *shaded == material)
			return composed;
		const auto published = _registry.Publish(name, material);
		if (!published.record)
			return a_file;
		composed = published.record->id;
		if (*_rows.Shaded(composed) != material)
			_rows.Edit(composed, std::move(material));
		return composed;
	}

	void SkinLibrary::Reload()
	{
		_characters.Load();
		// A file that is gone must not keep its old values.
		for (const auto& [name, id] : _files) {
			if (id != 0)
				_registry.Replace(id, {});
		}
		_composed.clear();
		_files.clear();
		_textures.clear();
		_rejected = 0;
		_rows.DropEdits();
	}

	std::size_t SkinLibrary::FileCount() const
	{
		return std::ranges::count_if(_files, [](const auto& a_file) { return a_file.second != 0; });
	}

	std::string SkinLibrary::File(const std::string& a_name)
	{
		return "Data\\" + a_name;
	}

	Material SkinLibrary::Shown(const std::string& a_name)
	{
		const auto* material = _rows.Shaded(Find(a_name));
		return material ? *material : Material{};
	}

	Material SkinLibrary::Saved(const std::string& a_name)
	{
		// After a reload the record is blank until the file is read again.
		static_cast<void>(Find(a_name));
		const auto* record = _registry.Find(a_name);
		return record ? record->material : Material{};
	}

	void SkinLibrary::Preview(const std::string& a_name, Material a_material)
	{
		auto& id = _files[a_name];
		const bool empty = a_material.Empty();
		if (id == 0 && !empty)
			id = Publish(a_name, Saved(a_name));
		if (id != 0)
			_rows.Edit(id, std::move(a_material));
		// As in Load, an empty file overrides nothing.
		if (empty)
			id = 0;
	}

	std::expected<void, std::string> SkinLibrary::Save(const std::string& a_name, const Material& a_material)
	{
		const auto path = File(a_name);
		const auto previous = materials::ReadMaterialFile(path);
		if (previous && !*previous)
			return std::unexpected(previous->error());
		if (previous || !a_material.Empty()) {
			const auto text = EncodeMaterial(previous ? std::string_view(**previous) : std::string_view(), a_material);
			if (!text)
				return std::unexpected(text.error());
			if (const auto written = materials::WriteMaterialFile(path, *text); !written)
				return written;
		}
		Preview(a_name, a_material);
		if (const auto* record = _registry.Find(a_name))
			_registry.Replace(record->id, a_material);
		return {};
	}
}
