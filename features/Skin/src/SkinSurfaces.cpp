#include "SkinSurfaces.h"

#include "RE/A/Actor.h"
#include "RE/B/BGSHeadPart.h"
#include "RE/B/BGSTextureSet.h"
#include "RE/B/BSGeometry.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/T/TESNPC.h"
#include "RE/T/TESObjectREFR.h"
#include "RE/T/TESRace.h"

#include <algorithm>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace cs::features::skin
{
	namespace
	{
		// Upstream's intervals, in frames.
		constexpr std::uint32_t kRefreshInterval = 120;
		constexpr std::uint32_t kUnseenLimit = 600;

		// LooksMenu names its overlay shapes this way; they show their own art.
		constexpr std::string_view kOverlayPrefix = "Layer [";

		// What a shape shows and who wears it.
		struct Surface
		{
			const RE::Actor* owner = nullptr;
			RE::BSTextureSet* textures = nullptr;
		};

		RE::BGSTextureSet* HeadPartTextures(const RE::TESNPC& a_npc)
		{
			const auto parts = a_npc.GetHeadParts();
			const auto face = std::ranges::find_if(parts, [](const auto* a_part) { return a_part && a_part->type == RE::BGSHeadPart::HeadPartType::kFace; });
			return face != parts.end() ? (*face)->textureSet : nullptr;
		}

		// The shown textures are made per NPC from this set, so it names the file.
		RE::BGSTextureSet* FaceTextures(const RE::Actor& a_actor)
		{
			auto* npc = a_actor.GetNPC();
			if (!npc)
				return nullptr;
			npc = npc->GetRootFaceNPC();
			if (npc->headRelatedData && npc->headRelatedData->faceDetails)
				return npc->headRelatedData->faceDetails;
			const auto* race = npc->GetFormRace();
			const auto* faces = race ? race->faceRelatedData[npc->GetSex() == RE::SEX::kFemale ? 1 : 0] : nullptr;
			return faces && faces->defaultFaceDetailsTextureSet ? faces->defaultFaceDetailsTextureSet : HeadPartTextures(*npc);
		}

		Surface Describe(RE::BSGeometry& a_geometry, bool a_face)
		{
			Surface surface;
			auto* property = static_cast<RE::BSShaderProperty*>(a_geometry.properties[1].get());
			if (!property || !property->material || std::string_view(a_geometry.name).starts_with(kOverlayPrefix))
				return surface;
			const auto* reference = RE::TESObjectREFR::FindReferenceFor3D(&a_geometry);
			surface.owner = reference ? reference->As<RE::Actor>() : nullptr;
			if (a_face && surface.owner)
				surface.textures = FaceTextures(*surface.owner);
			if (!surface.textures)
				surface.textures = static_cast<RE::BSLightingShaderMaterialBase*>(property->material)->textureSet.get();
			return surface;
		}

		// Upstream's rule: the normal map's file or entry wins over the diffuse map's.
		SurfaceMaterial MaterialOf(const Surface& a_surface, SkinLibrary& a_library, ShownSkin& a_shown)
		{
			using enum RE::BSShaderProperty::TextureTypeEnum;
			const auto* character = a_library.Characters().Find(a_surface.owner);
			std::optional<std::string> name;
			RecordId file = 0;
			for (const auto type : { kNormal, kBase }) {
				const char* path = a_surface.textures ? a_surface.textures->GetTextureFilename(type) : nullptr;
				auto candidate = path ? MaterialFileName(path) : std::nullopt;
				if (!candidate)
					continue;
				name = std::move(candidate);
				file = a_library.Find(*name);
				if (file != 0 || (character && character->materials.contains(*name)))
					break;
			}
			if (name && a_surface.owner)
				a_shown = { a_surface.owner->GetFormID(), *name };
			return a_library.Show(name && character ? a_library.Compose(*name, file, *character) : file);
		}
	}

	SurfaceMaterial SkinSurfaces::Lookup(RE::BSGeometry& a_geometry, const RE::BSLightingShaderProperty& a_property, bool a_face)
	{
		const auto* material = static_cast<const RE::BSLightingShaderMaterialBase*>(a_property.material);
		const Source source{ material, material ? material->textureSet.get() : nullptr, a_geometry.parent, a_face };
		std::scoped_lock lock(_mutex);
		auto& entry = _entries[&a_geometry];
		if (!entry.geometry || entry.source != source)
			entry = { .geometry = RE::NiPointer<RE::BSGeometry>(&a_geometry), .source = source };
		entry.seen = _frame;
		return entry.material;
	}

	void SkinSurfaces::Update(SkinLibrary& a_library)
	{
		struct Job
		{
			RE::NiPointer<RE::BSGeometry> geometry;
			Source source;
			SurfaceMaterial material;
			ShownSkin shown;
		};
		std::vector<Job> jobs;
		// Released outside the lock, where a last reference may destroy a shape.
		std::vector<Entry> dropped;
		{
			std::scoped_lock lock(_mutex);
			++_frame;
			std::erase_if(_entries, [&](auto& a_item) {
				auto& entry = a_item.second;
				if (_frame - entry.seen <= kUnseenLimit)
					return false;
				dropped.push_back(std::move(entry));
				return true;
			});
			for (const auto& [shape, entry] : _entries) {
				if (entry.pending || _frame - entry.resolved >= kRefreshInterval)
					jobs.push_back({ entry.geometry, entry.source });
			}
		}
		if (jobs.empty())
			return;
		for (auto& job : jobs)
			job.material = MaterialOf(Describe(*job.geometry, job.source.face), a_library, job.shown);
		std::scoped_lock lock(_mutex);
		for (auto& job : jobs) {
			const auto found = _entries.find(job.geometry.get());
			if (found == _entries.end() || found->second.source != job.source)
				continue;
			found->second.material = std::move(job.material);
			found->second.shown = std::move(job.shown);
			found->second.resolved = _frame;
			found->second.pending = false;
		}
	}

	void SkinSurfaces::Refresh()
	{
		std::scoped_lock lock(_mutex);
		for (auto& [shape, entry] : _entries)
			entry.pending = true;
	}

	void SkinSurfaces::Clear()
	{
		decltype(_entries) dropped;
		std::scoped_lock lock(_mutex);
		dropped.swap(_entries);
	}

	std::vector<ShownSkin> SkinSurfaces::Shown() const
	{
		std::set<ShownSkin> shown;
		std::scoped_lock lock(_mutex);
		for (const auto& [shape, entry] : _entries) {
			if (entry.shown.actor != 0)
				shown.insert(entry.shown);
		}
		return { shown.begin(), shown.end() };
	}

	std::size_t SkinSurfaces::Count() const
	{
		std::scoped_lock lock(_mutex);
		return _entries.size();
	}
}
