#pragma once

#include "Render/FrameBuffer.h"
#include "Render/RenderExtents.h"

#include <d3d11.h>
#include <winrt/base.h>

#include <array>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace cs::features::effects
{
	// [RAYS] uses the visible disc, independently of the directional shadow caster.
	struct RayLight
	{
		std::array<float, 3> direction{}, color{}, horizon{};
		float billboardTan = 0.0f;
		float multiplier = 0.0f;
		float skyAmount = 0.0f;
		int type = 0, quality = 2;
		bool sun = true, linearMath = false;
	};

	struct RayFrame
	{
		const engine::WorldCameraRecord* camera = nullptr;
		render::RenderResolution size{};
		ID3D11RenderTargetView* target = nullptr;
		ID3D11ShaderResourceView* depth = nullptr;
		ID3D11ShaderResourceView* clouds = nullptr;
		ID3D11ShaderResourceView* terrain = nullptr;
		ID3D11SamplerState* linear = nullptr;
		ID3D11VertexShader* vertex = nullptr;
		ID3D11InputLayout* layout = nullptr;
		ID3D11Buffer* quad = nullptr;
		ID3D11RasterizerState* raster = nullptr;
		bool volume = false;
		RayLight light;
	};

	class Rays
	{
	public:
		using Defines = std::vector<std::pair<const char*, const char*>>;
		struct Compiler
		{
			std::function<winrt::com_ptr<ID3D11PixelShader>(const wchar_t*, const Defines&)> pixel;
			std::function<winrt::com_ptr<ID3D11ComputeShader>(const wchar_t*, const Defines&)> compute;
		};
		struct Result
		{
			bool volume = false, shafts = false, failed = false;
		};

		Rays();
		~Rays();
		void Reset();

		// The caller supplies an isolated context with the frame's shared b5 and b6.
		// The game and the WARP checks run the same passes with different shader roots.
		Result Draw(ID3D11DeviceContext* context, const RayFrame& frame, const Compiler& compiler);

	private:
		struct Pipeline;
		std::unique_ptr<Pipeline> pipeline;
	};
}
