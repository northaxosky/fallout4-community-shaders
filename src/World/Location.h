#pragma once

#include <string>
#include <vector>

namespace RE
{
	class BGSLocation;
	class TESForm;
	class TESObjectCELL;
	class TESRegion;
	class TESWorldSpace;
}

namespace cs::engine
{
	// Where the player stands; null members where there is none.
	struct Whereabouts
	{
		RE::TESObjectCELL* cell = nullptr;
		RE::BGSLocation* location = nullptr;
		RE::TESWorldSpace* worldspace = nullptr;
		RE::TESRegion* region = nullptr;
	};

	Whereabouts GetWhereabouts();
	// Worldspace, location types, region, locations from the outermost, cell.
	std::vector<RE::TESForm*> GetLocationTargets(const Whereabouts& a_where);
	// Every place the plugins name, interiors without a name left out.
	std::vector<RE::TESForm*> GetAllLocationTargets();
	// "Location: Sanctuary Hills"; the form key stands in for a missing name.
	std::string DescribeLocationTarget(const RE::TESForm& a_form);
}
