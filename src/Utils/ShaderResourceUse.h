#pragma once

#include "Render/SubstrateSlots.h"
#include "Utils/ShaderBufferBindings.h"

#include <atomic>
#include <cstdint>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <optional>
#include <winrt/base.h>

namespace cs::util
{
	struct ShaderResourceUse
	{
		// Unknown (never reflected) assumes every slot is declared.
		std::uint16_t declared = UINT16_MAX;
		// Bit i: binds render::kSlotTable[i] under a listed name.
		SubstrateSlotMask slots{};

		[[nodiscard]] bool Binds(const render::SlotBlock& a_block) const noexcept
		{
			const auto index = render::SlotTableIndex(a_block);
			return index < render::kSlotTable.size() && ((slots[index / 64] >> (index % 64)) & 1) != 0;
		}
	};

	// Slots publish first, so a reader never pairs a new mask with old slots.
	class AtomicShaderResourceUse
	{
	public:
		void store(const ShaderResourceUse& a_use) noexcept
		{
			for (std::size_t i = 0; i < _slots.size(); ++i)
				_slots[i].store(a_use.slots[i], std::memory_order_relaxed);
			_declared.store(a_use.declared, std::memory_order_release);
		}

		[[nodiscard]] ShaderResourceUse load() const noexcept
		{
			const auto declared = _declared.load(std::memory_order_acquire);
			ShaderResourceUse use{ .declared = declared };
			for (std::size_t i = 0; i < _slots.size(); ++i)
				use.slots[i] = _slots[i].load(std::memory_order_relaxed);
			return use;
		}

	private:
		std::atomic<std::uint16_t> _declared{ ShaderResourceUse{}.declared };
		std::array<std::atomic<std::uint64_t>, SubstrateSlotMask{}.size()> _slots{};
	};

	[[nodiscard]] inline std::optional<ShaderResourceUse> ReflectShaderResources(ID3D11ShaderReflection* reflection)
	{
		D3D11_SHADER_DESC desc{};
		if (FAILED(reflection->GetDesc(&desc)))
			return std::nullopt;
		ShaderResourceUse use{ .declared = 0, .slots = ScanSubstrateSlots(reflection).bound };
		for (UINT index = 0; index < desc.BoundResources; ++index) {
			D3D11_SHADER_INPUT_BIND_DESC binding{};
			if (FAILED(reflection->GetResourceBindingDesc(index, &binding)))
				return std::nullopt;
			if (binding.Type != D3D_SIT_SAMPLER)
				continue;
			for (UINT slot = binding.BindPoint; slot < binding.BindPoint + binding.BindCount && slot < 16; ++slot)
				use.declared |= static_cast<std::uint16_t>(1u << slot);
		}
		return use;
	}

	[[nodiscard]] inline std::optional<ShaderResourceUse> ReflectShaderResources(const void* a_bytecode, std::size_t a_size)
	{
		winrt::com_ptr<ID3D11ShaderReflection> reflection;
		if (FAILED(D3DReflect(a_bytecode, a_size, IID_PPV_ARGS(reflection.put()))))
			return std::nullopt;
		return ReflectShaderResources(reflection.get());
	}
}
