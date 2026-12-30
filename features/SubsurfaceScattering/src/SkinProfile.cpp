#include "SkinProfile.h"

#include "Log.h"
#include "Render/PrepassTechnique.h"
#include "Render/RaceKeywords.h"

#include "RE/B/BSRenderPass.h"

namespace cs::features::subsurface_scattering
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.subsurfacescattering");

		// FO4: no IsBeastRace keyword; races with any of these are Base.
		constinit cs::engine::RaceKeywords g_baseRaces{ std::array<std::string_view, 5>{
			"ActorTypeGhoul",
			"ActorTypeSuperMutant",
			"ActorTypeSuperMutantBehemoth",
			"ActorTypeCreature",
			"ActorTypeAnimal" } };
	}

	void ResolveBaseRaceKeywords()
	{
		if (const auto missing = g_baseRaces.Resolve(); !missing.empty())
			L->warn("{} keyword is unavailable; using the default SSS skin classification", missing);
	}

	bool IsHumanSkinDraw(cs::engine::PrepassDrawContext& a_draw) noexcept
	{
		auto* pass = a_draw.pass;
		namespace pt = cs::engine::prepass_technique;
		// FO4: the pass enum carries the skin flags; every prepass draw is deferred.
		if (!g_baseRaces.Resolved() || !pass || !(pass->passEnum & (pt::kSkinTint | pt::kFace)))
			return false;

		const auto* race = a_draw.Race();
		return race && !g_baseRaces.HasAny(*race);
	}
}
