#pragma once

#include "Render/ScopedContextState.h"

namespace Effects11Util
{
	// Isolate FX passes from the engine's shaders, UAVs and constant buffer ranges.
	// The saved context also covers bindings an effect may change before throwing.
	class D3D11FullStateBackup
	{
	public:
		D3D11FullStateBackup(ID3D11DeviceContext* a_context, ID3DDeviceContextState* a_state) :
			context(a_context), state(a_context, a_state) {}

		~D3D11FullStateBackup()
		{
			// Drop temporary views before the swap back. No effect may inherit them next frame.
			if (IsActive())
				context->ClearState();
		}

		[[nodiscard]] bool IsActive() const noexcept { return state.IsActive(); }

	private:
		ID3D11DeviceContext* context;
		cs::render::ScopedContextState state;
	};
}
