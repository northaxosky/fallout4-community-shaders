#include "MaterialRegistry.h"

#include "Format/PbrValidation.h"
#include "Utils/StringCompare.h"

#include <algorithm>

namespace cs::features::true_pbr
{
	namespace
	{
		constexpr std::string_view kMaterialsRoot = "materials\\";
	}

	std::optional<std::string> CanonicalName(std::string_view a_path)
	{
		auto name = util::ToLowerAscii(a_path);
		std::ranges::replace(name, '/', '\\');
		for (auto at = name.find(kMaterialsRoot); at != std::string::npos; at = name.find(kMaterialsRoot, at + 1)) {
			if (at == 0 || name[at - 1] == '\\')
				return name.substr(at);
		}
		return std::nullopt;
	}

	MaterialRegistry::MaterialRegistry() :
		_slots(std::make_unique<std::atomic<const MaterialRecord*>[]>(kCapacity))
	{}

	std::expected<Ingested, Rejection> MaterialRegistry::Ingest(std::string_view a_canonicalName, PbrMaterial a_material)
	{
		auto validation = Normalize(a_material);
		if (!validation.errors.empty())
			return std::unexpected(Rejection{ std::move(validation.errors) });

		Ingested result{ nullptr, IngestOutcome::kPublished, std::move(validation.warnings) };
		const auto key = util::ToLowerAscii(a_canonicalName);
		std::unique_lock lock(_lock);
		if (const auto found = _byName.find(key); found != _byName.end()) {
			result.record = found->second;
			result.outcome = result.record->material == a_material ? IngestOutcome::kReused : IngestOutcome::kChangedOnDisk;
			return result;
		}

		const auto next = _count.load(std::memory_order_relaxed) + 1;
		if (next >= kCapacity)
			return std::unexpected(Rejection{ { "Material record table is full." } });
		const auto& owned = _owned.emplace_back(std::make_unique<const MaterialRecord>(
			MaterialRecord{ static_cast<RecordId>(next), key, std::move(a_material) }));
		_byName.emplace(key, owned.get());
		_slots[next].store(owned.get(), std::memory_order_release);
		_count.store(next, std::memory_order_release);
		result.record = owned.get();
		return result;
	}

	void MaterialRegistry::Replace(RecordId a_id, PbrMaterial a_material)
	{
		std::unique_lock lock(_lock);
		const auto* record = Get(a_id);
		if (!record)
			return;
		const auto* replacement = _owned.emplace_back(std::make_unique<const MaterialRecord>(
														  MaterialRecord{ a_id, record->name, std::move(a_material) }))
		                              .get();
		_byName[replacement->name] = replacement;
		_slots[a_id].store(replacement, std::memory_order_release);
	}

	const MaterialRecord* MaterialRegistry::Find(std::string_view a_canonicalName) const
	{
		std::shared_lock lock(_lock);
		const auto found = _byName.find(util::ToLowerAscii(a_canonicalName));
		return found == _byName.end() ? nullptr : found->second;
	}

	const MaterialRecord* MaterialRegistry::Get(RecordId a_id) const noexcept
	{
		if (a_id == 0 || a_id > Count())
			return nullptr;
		return _slots[a_id].load(std::memory_order_acquire);
	}

	MaterialRegistry& Records()
	{
		static MaterialRegistry registry;
		return registry;
	}
}
