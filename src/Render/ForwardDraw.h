#pragma once

#include "Render/ShaderInjectionTargets.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace RE
{
	class BSRenderPass;
	class BSShaderAccumulator;
}

namespace cs
{
	class Feature;
}

namespace cs::render::forward_draw
{
	// Mirrors Permutation::ExtraFlags in FO4\Permutation.hlsli.
	enum ExtraFlags : std::uint32_t
	{
		kInWorld = 1u << 0,
		kIsSun = 1u << 4,
		kSourceAlphaBlend = 1u << 8,
		kGlass = 1u << 9,
		kIsMoon = 1u << 11,
		kIsSunGlare = 1u << 17
	};

	// Mirrors cbuffer PerShader in FO4\Permutation.hlsli.
	struct alignas(16) ForwardDrawCB
	{
		std::uint32_t ExtraShaderDescriptor = 0;
		float EffectRadius = 0.0f;
		std::uint32_t WeatherDrawIndex = 0;
		std::uint32_t PerShaderPad = 0;
	};
	static_assert(sizeof(ForwardDrawCB) == 16);

	inline constexpr std::array kTargets{ engine::ShaderInjectionTarget::kEffect, engine::ShaderInjectionTarget::kBsSky,
		engine::ShaderInjectionTarget::kBsWater, engine::ShaderInjectionTarget::kBsLighting };

	[[nodiscard]] constexpr bool Covers(engine::ShaderInjectionTarget a_target) noexcept
	{
		for (const auto target : kTargets) {
			if (target == a_target)
				return true;
		}
		return false;
	}

	struct Draw
	{
		RE::BSRenderPass* pass = nullptr;
		engine::ShaderInjectionTarget target = engine::ShaderInjectionTarget::kCount;
		bool inWorld = false;
		bool firstPerson = false;
		// Sky sun or sun glare, as upstream's IsSun.
		bool sun = false;
		bool sunGlare = false;
		bool moon = false;
		// Alpha 0 leaves the target unchanged.
		bool sourceAlphaBlend = false;
		float effectRadius = 0.0f;
		// Rain and snow draw one mesh several times; which draw this is.
		std::uint32_t weatherDrawIndex = 0;
	};

	using Observer = void (*)(const Draw&);
	// Startup only; runs before the engine SetupGeometry, quarantined.
	void Subscribe(Feature* a_owner, std::string_view a_label,
		std::initializer_list<engine::ShaderInjectionTarget> a_targets, Observer a_observer);

	// From an observer: marks the observed draw for its shader.
	void AddExtraFlag(ExtraFlags a_flag) noexcept;
	// True while the observed draw carries the flag.
	[[nodiscard]] bool HasExtraFlag(ExtraFlags a_flag) noexcept;
	// Valid during the substituted sky draw after the descriptor was bound.
	[[nodiscard]] bool IsWorldSunDisc() noexcept;

	void Install();
	void Initialize(ID3D11Device* a_device);
	void BindDescriptor(ID3D11DeviceContext* a_context) noexcept;
}
