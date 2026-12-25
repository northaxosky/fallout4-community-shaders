#pragma once

#include "Render/SubstrateSlots.h"
#include "Utils/ShaderBufferBindings.h"

#include <cstdint>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <optional>
#include <string_view>
#include <winrt/base.h>

namespace cs::util
{
	// Packed into 8 bytes so variants can hold it in a lock-free atomic.
	struct ShaderResourceUse
	{
		// Unknown (never reflected) assumes every slot is declared.
		std::uint64_t declared: 16 = UINT16_MAX;
		// Declares the host-owned sampler by its shader name, not just its slot.
		std::uint64_t hostLinearClamp: 1 = 0;
		// Bit i: binds render::kSlotTable[i] under a listed name.
		std::uint64_t slots: 47 = 0;

		[[nodiscard]] bool Binds(const render::SlotBlock& a_block) const noexcept
		{
			const auto index = render::SlotTableIndex(a_block);
			return index < render::kSlotTable.size() && ((slots >> index) & 1) != 0;
		}
	};
	static_assert(render::kSlotTable.size() <= 47);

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
				use.declared |= std::uint64_t{ 1 } << slot;
			if (binding.BindPoint == render::kLinearClampSamplerSlot && std::string_view(binding.Name) == "LinearSampler")
				use.hostLinearClamp = true;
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
