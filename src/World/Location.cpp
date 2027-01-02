#include "World/Location.h"

#include "World/EditorIDs.h"
#include "World/FormKey.h"

#include "RE/B/BGSKeyword.h"
#include "RE/B/BGSLocation.h"
#include "RE/P/PlayerCharacter.h"
#include "RE/S/Sky.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESRegion.h"
#include "RE/T/TESRegionList.h"
#include "RE/T/TESWorldSpace.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <string_view>

namespace cs::engine
{
	namespace
	{
		constexpr std::string_view kLocationTypePrefix = "LocType";

		// The sky knows which overlapping region won; the cell lists them all.
		RE::TESRegion* GetRegion(RE::TESObjectCELL& a_cell)
		{
			if (const auto* sky = RE::Sky::GetSingleton(); sky && sky->currentRegion)
				return sky->currentRegion;
			if (auto* regions = a_cell.GetRegionList(false)) {
				for (auto* region : *regions) {
					if (region)
						return region;
				}
			}
			return nullptr;
		}

		bool IsLocationType(const RE::BGSKeyword& a_keyword)
		{
			return std::string_view(a_keyword.formEditorID).starts_with(kLocationTypePrefix);
		}
	}

	Whereabouts GetWhereabouts()
	{
		Whereabouts where;
		const auto* player = RE::PlayerCharacter::GetSingleton();
		where.cell = player ? player->GetParentCell() : nullptr;
		if (!where.cell)
			return where;
		where.location = player->GetCurrentLocation();
		if (!where.location)
			where.location = where.cell->GetLocation();
		if (where.cell->IsExterior()) {
			where.worldspace = where.cell->worldSpace;
			where.region = GetRegion(*where.cell);
		}
		return where;
	}

	std::vector<RE::TESForm*> GetLocationTargets(const Whereabouts& a_where)
	{
		std::vector<RE::TESForm*> targets;
		const auto add = [&](RE::TESForm* a_form) {
			if (a_form && !std::ranges::contains(targets, a_form))
				targets.push_back(a_form);
		};
		add(a_where.worldspace);
		if (a_where.location) {
			// Only the innermost location's types describe the place.
			std::vector<RE::BGSKeyword*> types;
			a_where.location->ForEachKeyword([&](RE::BGSKeyword* a_keyword) {
				if (IsLocationType(*a_keyword))
					types.push_back(a_keyword);
				return RE::BSContainer::ForEachResult::kContinue;
			});
			std::ranges::sort(types, {}, [](const RE::BGSKeyword* a_keyword) { return FormKey(a_keyword); });
			std::ranges::for_each(types, add);
		}
		add(a_where.region);
		std::vector<RE::BGSLocation*> locations;
		for (auto* location = a_where.location; location && !std::ranges::contains(locations, location); location = location->parentLoc)
			locations.push_back(location);
		std::ranges::for_each(locations.rbegin(), locations.rend(), add);
		add(a_where.cell);
		return targets;
	}

	std::vector<RE::TESForm*> GetAllLocationTargets()
	{
		std::vector<RE::TESForm*> targets;
		const auto accepts = [](const RE::TESForm* a_form) {
			if (const auto* keyword = a_form->As<RE::BGSKeyword>())
				return IsLocationType(*keyword);
			// Without a worldspace it covers no cell.
			if (const auto* region = a_form->As<RE::TESRegion>())
				return region->worldSpace != nullptr;
			if (const auto* cell = a_form->As<RE::TESObjectCELL>()) {
				const char* name = cell->GetFullName();
				return (name && *name) || !GetEditorID(cell).empty();
			}
			return true;
		};
		for (const auto type : { RE::TESWorldSpace::FORM_ID, RE::BGSKeyword::FORM_ID, RE::TESRegion::FORM_ID, RE::BGSLocation::FORM_ID, RE::TESObjectCELL::FORM_ID })
			std::ranges::copy_if(GetRecords(type), std::back_inserter(targets), accepts);
		return targets;
	}

	std::string DescribeLocationTarget(const RE::TESForm& a_form)
	{
		const auto describe = [&](std::string_view a_kind, std::string_view a_name) {
			return std::format("{}: {}", a_kind, a_name.empty() ? FormKey(&a_form) : std::string(a_name));
		};
		const auto fullNameOrID = [&](const RE::TESFullName& a_name) {
			const char* name = a_name.GetFullName();
			return std::string_view(name && *name ? name : a_form.GetFormEditorID());
		};
		if (const auto* worldspace = a_form.As<RE::TESWorldSpace>())
			return describe("Worldspace", fullNameOrID(*worldspace));
		if (const auto* keyword = a_form.As<RE::BGSKeyword>()) {
			auto name = std::string_view(keyword->formEditorID);
			if (name.starts_with(kLocationTypePrefix))
				name.remove_prefix(kLocationTypePrefix.size());
			return describe("Location type", name);
		}
		if (a_form.As<RE::TESRegion>())
			return describe("Region", GetEditorID(&a_form));
		if (const auto* location = a_form.As<RE::BGSLocation>())
			return describe("Location", fullNameOrID(*location));
		if (const auto* cell = a_form.As<RE::TESObjectCELL>())
			return describe("Cell", fullNameOrID(*cell));
		return FormKey(&a_form);
	}
}
