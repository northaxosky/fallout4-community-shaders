#include "TextureSetHooks.h"

#include "MaterialRegistry.h"
#include "Render/HookRegistry.h"

#include "RE/B/BGSTextureSet.h"

#include <atomic>
#include <string>

namespace cs::features::true_pbr
{
	namespace
	{
		using Slot = RE::BSShaderProperty::TextureTypeEnum;

		std::atomic<std::size_t> g_cleared{ 0 };

		// MNAM omits the materials\ root the engine prepends.
		const MaterialRecord* FindLeaf(const RE::BGSTextureSet& a_set)
		{
			const std::string_view leaf = a_set.materialName.c_str();
			if (leaf.empty())
				return nullptr;
			const auto name = CanonicalName(std::string("materials\\").append(leaf));
			return name ? Records().Find(*name) : nullptr;
		}

		struct BGSTextureSet_GetTexturesFromMaterial
		{
			static void thunk(RE::BGSTextureSet* a_this)
			{
				func(a_this);
				if (!FindLeaf(*a_this))
					return;
				// The copy moved RMAOS and feature maps into slots non-PBR users read.
				for (const auto slot : { Slot::kWrinkles, Slot::kMultilayer, Slot::kSmoothSpec })
					a_this->SetTextureFilename(slot, "");
				g_cleared.fetch_add(1, std::memory_order_relaxed);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	bool InstallTextureSetHooks()
	{
		static bool installed = false;
		return engine::EnsureDetourInstalled<BGSTextureSet_GetTexturesFromMaterial>(installed, RE::ID::BGSTextureSet::GetTexturesFromMaterial, "BGSTextureSet::GetTexturesFromMaterial");
	}

	TextureSetCounts TextureSetStats() noexcept
	{
		return { g_cleared.load(std::memory_order_relaxed) };
	}
}
