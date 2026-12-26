#pragma once

struct ID3D11DeviceContext;

namespace cs::engine
{
	// For stages that do not bind the G-buffer themselves.
	void BindGBufferViews(ID3D11DeviceContext* a_context) noexcept;
	// Light and reflection passes read MRT2 after the prepass releases it.
	void BindGBufferEnvironmentView(ID3D11DeviceContext* a_context) noexcept;
}
