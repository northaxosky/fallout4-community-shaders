#pragma once

struct ID3D11DeviceContext;

namespace cs
{
	class Feature;
}

namespace cs::features::true_pbr
{
	// Startup only; records the material of each forward lighting draw.
	void SubscribeForwardDraws(Feature& a_owner);
	void CreateForwardDrawBuffer();
	void BindForwardDraw(ID3D11DeviceContext* a_context);
}
