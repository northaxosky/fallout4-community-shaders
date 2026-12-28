#pragma once

#include "Render/ShaderInjectionTargets.h"
#include "Render/ShaderStage.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace cs
{
	class Feature;
}

namespace cs::engine
{
	using ShaderDefineOptions = std::vector<std::pair<std::string_view, std::string_view>>;

	class ShaderDefineProvider
	{
	public:
		virtual ~ShaderDefineProvider() = default;
		virtual std::string_view GetShaderDefineName() const { return {}; }
		virtual ShaderDefineOptions GetShaderDefineOptions(ShaderInjectionTarget = ShaderInjectionTarget::kCount) const { return {}; }
		virtual bool HasShaderDefine(ShaderInjectionTarget) const { return false; }
		virtual ShaderStageMask GetShaderDefineStages(ShaderInjectionTarget a_target) const
		{
			return ShaderStageBit(a_target == ShaderInjectionTarget::kDfTiledLighting ? ShaderStage::kCompute : ShaderStage::kPixel);
		}
		virtual bool IsLoaded() const { return true; }
		virtual Feature* GetRuntimeOwner() const noexcept { return nullptr; }
		virtual bool RequiresShaderGraphicsPair(ShaderInjectionTarget) const { return false; }
		// The registered declaration behind this provider; null when it has none.
		virtual const ShaderDefineProvider* GetShaderDefineDeclaration() const noexcept { return nullptr; }

		bool IsFullscreenDebugSelected() const noexcept { return _fullscreenDebugSelected.load(std::memory_order_acquire); }

		// Return only targets whose compile options changed; mode changes need no recompile.
		std::vector<ShaderInjectionTarget> SetFullscreenDebugSelected(bool a_selected)
		{
			if (IsFullscreenDebugSelected() == a_selected)
				return {};
			std::array<ShaderDefineOptions, kShaderInjectionTargets.size()> previous;
			for (const auto& target : kShaderInjectionTargets)
				previous[static_cast<std::size_t>(target.id)] = GetShaderDefineOptions(target.id);
			_fullscreenDebugSelected.store(a_selected, std::memory_order_release);
			std::vector<ShaderInjectionTarget> changed;
			for (const auto& target : kShaderInjectionTargets) {
				if (HasShaderDefine(target.id) && previous[static_cast<std::size_t>(target.id)] != GetShaderDefineOptions(target.id))
					changed.push_back(target.id);
			}
			return changed;
		}

	private:
		std::atomic_bool _fullscreenDebugSelected{ false };
	};

	struct ShaderContribution
	{
		std::string_view name;
		const ShaderDefineProvider* provider = nullptr;
	};

	// ShaderDefines.h headers register here so tools can enumerate them.
	inline std::vector<ShaderContribution>& GetShaderContributionRegistry()
	{
		static std::vector<ShaderContribution> registry;
		return registry;
	}

	struct RegisterShaderContribution
	{
		RegisterShaderContribution(std::string_view a_name, const ShaderDefineProvider& a_provider)
		{
			GetShaderContributionRegistry().push_back({ a_name, &a_provider });
		}
	};

	// A define a draw scope adds to one source's replacements on one stage.
	struct ScopedShaderDefine
	{
		std::string_view name;
		ShaderInjectionTarget target = ShaderInjectionTarget::kCount;
		ShaderStage stage = ShaderStage::kPixel;
		std::string_view source;
		// The contribution these replacements need; tests compile them together.
		const ShaderDefineProvider* owner = nullptr;
	};

	// Prewarm and the shader tests compile each entry beside its owner.
	inline std::vector<const ScopedShaderDefine*>& GetScopedShaderDefineRegistry()
	{
		static std::vector<const ScopedShaderDefine*> registry;
		return registry;
	}

	struct RegisterScopedShaderDefine
	{
		explicit RegisterScopedShaderDefine(const ScopedShaderDefine& a_define)
		{
			GetScopedShaderDefineRegistry().push_back(&a_define);
		}
	};

	// A second contributor that follows its feature's load state.
	class OwnedShaderDefineProvider final : public ShaderDefineProvider
	{
	public:
		OwnedShaderDefineProvider(const ShaderDefineProvider& a_declaration, const ShaderDefineProvider& a_owner) noexcept :
			_declaration(a_declaration), _owner(a_owner)
		{}

		std::string_view GetShaderDefineName() const override { return _declaration.GetShaderDefineName(); }
		ShaderDefineOptions GetShaderDefineOptions(ShaderInjectionTarget a_target = ShaderInjectionTarget::kCount) const override { return _declaration.GetShaderDefineOptions(a_target); }
		bool HasShaderDefine(ShaderInjectionTarget a_target) const override { return _declaration.HasShaderDefine(a_target); }
		ShaderStageMask GetShaderDefineStages(ShaderInjectionTarget a_target) const override { return _declaration.GetShaderDefineStages(a_target); }
		bool IsLoaded() const override { return _owner.IsLoaded(); }
		Feature* GetRuntimeOwner() const noexcept override { return _owner.GetRuntimeOwner(); }
		bool RequiresShaderGraphicsPair(ShaderInjectionTarget a_target) const override { return _declaration.RequiresShaderGraphicsPair(a_target); }
		const ShaderDefineProvider* GetShaderDefineDeclaration() const noexcept override { return _declaration.GetShaderDefineDeclaration(); }

	private:
		const ShaderDefineProvider& _declaration;
		const ShaderDefineProvider& _owner;
	};

	struct ShaderDefineDeclaration final : ShaderDefineProvider
	{
		ShaderDefineDeclaration(std::string_view a_name,
			std::initializer_list<ShaderInjectionTarget> a_targets,
			std::string_view a_debug = {},
			std::initializer_list<ShaderInjectionTarget> a_pairs = {},
			ShaderStageMask a_stages = 0,
			std::initializer_list<ShaderInjectionTarget> a_debugTargets = { ShaderInjectionTarget::kBsdfComposite }) :
			name(a_name), targets(a_targets), debug(a_debug), pairs(a_pairs), stages(a_stages), debugTargets(a_debugTargets)
		{}

		std::string_view GetShaderDefineName() const override { return name; }
		const ShaderDefineProvider* GetShaderDefineDeclaration() const noexcept override { return this; }
		ShaderDefineOptions GetShaderDefineOptions(ShaderInjectionTarget a_target = ShaderInjectionTarget::kCount) const override
		{
			return GetShaderDefineOptions(a_target, IsFullscreenDebugSelected());
		}
		ShaderDefineOptions GetShaderDefineOptions(ShaderInjectionTarget a_target, bool a_fullscreenDebugSelected) const
		{
			return a_fullscreenDebugSelected && !debug.empty() && ReachesDebugTarget(a_target) ?
			           ShaderDefineOptions{ { debug, "1" } } :
			           ShaderDefineOptions{};
		}
		bool HasShaderDefine(ShaderInjectionTarget a_target) const override
		{
			return std::ranges::find(targets, a_target) != targets.end();
		}
		bool RequiresShaderGraphicsPair(ShaderInjectionTarget a_target) const override { return std::ranges::find(pairs, a_target) != pairs.end(); }
		// A zero mask keeps the target's default stage.
		ShaderStageMask GetShaderDefineStages(ShaderInjectionTarget a_target) const override
		{
			return stages != 0 ? stages : ShaderDefineProvider::GetShaderDefineStages(a_target);
		}

		std::string_view name;
		std::vector<ShaderInjectionTarget> targets;
		std::string_view debug;
		std::vector<ShaderInjectionTarget> pairs;
		ShaderStageMask stages;
		std::vector<ShaderInjectionTarget> debugTargets;

	private:
		bool IsDebugTarget(ShaderInjectionTarget a_target) const
		{
			return HasShaderDefine(a_target) && std::ranges::find(debugTargets, a_target) != debugTargets.end();
		}
		// kCount queries feature-wide options, not an injection target.
		bool ReachesDebugTarget(ShaderInjectionTarget a_target) const
		{
			return a_target == ShaderInjectionTarget::kCount ?
			           std::ranges::any_of(debugTargets, [this](auto a_debugTarget) { return IsDebugTarget(a_debugTarget); }) :
			           IsDebugTarget(a_target);
		}
	};
}
