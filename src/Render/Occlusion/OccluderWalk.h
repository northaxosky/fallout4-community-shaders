#pragma once

namespace cs::engine::walk
{
	[[nodiscard]] inline RE::BSShaderProperty* ShaderOf(const RE::BSGeometry& a_geometry) noexcept
	{
		return netimmerse_cast<RE::BSShaderProperty*>(a_geometry.properties[1].get());
	}

	// The engine's gates on what the culler reaches and registers.
	namespace gate
	{
		// The stock walk skips radius-zero objects unless flagged always-draw.
		[[nodiscard]] inline bool UnusableBound(const RE::NiAVObject& a_object) noexcept
		{
			return !a_object.HasFlag(RE::NiAVObject::Flag::kAlwaysDraw) && a_object.worldBound.fRadius == 0.0f;
		}

		// FO4: the property flags RegisterObject_OcclusionMap passes on.
		[[nodiscard]] inline bool OcclusionRegisters(const RE::BSShaderProperty& a_property) noexcept
		{
			using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
			return a_property.flags.none(Flag::kSkinned, Flag::kDecal, Flag::kLODLandscape);
		}

		// FO4: what RegisterObject and RegisterObject_OcclusionMap accept.
		[[nodiscard]] inline bool Registrable(const RE::BSGeometry& a_geometry) noexcept
		{
			const auto* shader = ShaderOf(a_geometry);
			if (!shader || a_geometry.HasFlag(RE::NiAVObject::Flag::kSkipOcclusionRegister))
				return false;
			if (!a_geometry.rendererData && !a_geometry.skinInstance && !const_cast<RE::BSGeometry&>(a_geometry).IsParticlesGeom())
				return false;
			return OcclusionRegisters(*shader);
		}
	}

	// The reference root at or above a_object; only it carries userData.
	[[nodiscard]] inline const RE::NiAVObject* RefRoot(const RE::NiAVObject& a_object, const RE::NiAVObject* a_inherited) noexcept
	{
		return a_inherited || !a_object.userData ? a_inherited : &a_object;
	}

	// Inside a fade node: a switch's active child only; nested fades are nodes.
	template <class Visit>
	void ExpandFade(RE::NiAVObject& a_object, const RE::NiAVObject* a_ref, const Visit& a_visit)
	{
		if (a_object.GetAppCulled())
			return;
		a_ref = RefRoot(a_object, a_ref);
		if (auto* geometry = a_object.IsGeometry()) {
			if (gate::Registrable(*geometry))
				a_visit(*geometry, a_ref);
			return;
		}
		auto* node = a_object.IsNode();
		if (!node)
			return;
		// A switch node draws only its active child.
		if (const auto* switchNode = a_object.IsSwitchNode()) {
			if (auto* active = switchNode->GetActiveChild())
				ExpandFade(*active, a_ref, a_visit);
			return;
		}
		for (const auto& child : node->children) {
			if (child)
				ExpandFade(*child, a_ref, a_visit);
		}
	}

	// One container entry as the stock walk feeds it: geometry, fade nodes.
	template <class Visit>
	void ExpandEntry(RE::NiAVObject& a_object, const RE::NiAVObject* a_ref, const Visit& a_visit)
	{
		if (a_object.GetAppCulled() || gate::UnusableBound(a_object))
			return;
		if (a_object.IsFadeNode())
			return ExpandFade(a_object, a_ref, a_visit);
		a_ref = RefRoot(a_object, a_ref);
		if (auto* geometry = a_object.IsGeometry()) {
			if (gate::Registrable(*geometry))
				a_visit(*geometry, a_ref);
		} else if (auto* node = a_object.IsNode()) {
			for (const auto& child : node->children) {
				if (child)
					ExpandEntry(*child, a_ref, a_visit);
			}
		}
	}

	// Walks below a_stop under its ancestors' gates; nothing if they cut it.
	template <class Visit>
	void ExpandBelow(RE::NiAVObject& a_object, const RE::NiAVObject* a_stop, const Visit& a_visit)
	{
		// The outermost fade node above decides which gates apply on the way up.
		const RE::NiAVObject* fade = nullptr;
		for (auto* node = a_object.parent; node && node != a_stop; node = node->parent) {
			if (node->IsFadeNode())
				fade = node;
		}
		bool inFade = fade != nullptr;
		const RE::NiAVObject* child = &a_object;
		for (auto* node = a_object.parent; node && node != a_stop; child = node, node = node->parent) {
			if (node->GetAppCulled())
				return;
			if (node == fade)
				inFade = false;
			if (!inFade && gate::UnusableBound(*node))
				return;
			if (const auto* switchNode = inFade ? node->IsSwitchNode() : nullptr; switchNode && switchNode->GetActiveChild() != child)
				return;
		}
		if (fade)
			ExpandFade(a_object, nullptr, a_visit);
		else
			ExpandEntry(a_object, nullptr, a_visit);
	}
}
