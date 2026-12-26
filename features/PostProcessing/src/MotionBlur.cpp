#include "MotionBlur.h"

#include "Render/CanonicalDepth.h"
#include "Render/Engine.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"
#include "Render/SharedData.h"
#include "Utils/CSUtil.h"

namespace cs::features::post_processing
{
	MotionBlur::MotionBlur()
	{
		horizontal = util::RequireComputeShader("PostProcessing/MotionHorizontal", L"Data\\Shaders\\PostProcessing\\MotionBlur\\motionblur_horizontalpass.cs.hlsl");
		vertical = util::RequireComputeShader("PostProcessing/MotionVertical", L"Data\\Shaders\\PostProcessing\\MotionBlur\\motionblur_verticalpass.cs.hlsl");
		neighbor = util::RequireComputeShader("PostProcessing/MotionNeighbor", L"Data\\Shaders\\PostProcessing\\MotionBlur\\motionblur_neighborpass.cs.hlsl");
		filter = util::RequireComputeShader("PostProcessing/MotionBlur", L"Data\\Shaders\\PostProcessing\\MotionBlur\\motionblur_blurpass.cs.hlsl");
		reduction.Create("PostProcessing/MotionReduction");
		blur.Create("PostProcessing/MotionBlur");
	}

	ID3D11ShaderResourceView* MotionBlur::Draw(ID3D11DeviceContext* context, render::ComputePasses& passes, ID3D11ShaderResourceView* scene, const Settings& settings, UINT width, UINT height)
	{
		if (!scene || !settings.motion_blur || render::GetFrameState().mainOrLoading)
			return scene;
		// FO4 upscales motion vectors and depth in place before image space. The world latch still describes the smaller prepass.
		const auto live = render::ReadLiveResolution();
		if (!live.render.IsValid() || live.render.width != width || live.render.height != height)
			return scene;
		auto* motion = engine::GetRenderTargetSRV(RE::BSGraphics::RenderTargetID::kGBufferMotionVectors);
		// Compare first-person and world samples in the same depth projection.
		auto* depth = render::GetCinematicDepth(context);
		ID3D11SamplerState* samplers[]{ render::GetLinearClampSampler(), render::GetPointClampSampler() };
		if (!motion || !depth || !samplers[0] || !samplers[1])
			return scene;
		for (auto* source : { motion, depth }) {
			winrt::com_ptr<ID3D11Resource> resource;
			source->GetResource(resource.put());
			const auto texture = resource.try_as<ID3D11Texture2D>();
			if (!texture)
				return scene;
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			if (desc.SampleDesc.Count != 1 || desc.Width != width || desc.Height != height)
				return scene;
		}
		constexpr UINT grid = 20;
		constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		if (!tiles)
			tiles = render::CreateComputeTexture(grid, grid, format, "PostProcessing/MotionTiles");
		if (!neighbors)
			neighbors = render::CreateComputeTexture(grid, grid, format, "PostProcessing/MotionNeighbors");
		if (!strips || strips->desc.Height != height)
			strips = render::CreateComputeTexture(grid, height, format, "PostProcessing/MotionStrips");
		if (!output || output->desc.Width != width || output->desc.Height != height)
			output = render::CreateComputeTexture(width, height, format, "PostProcessing/MotionOutput");
		const std::array<float, 4> velocity{ settings.MotionScale(), 1, 1, 0 };
		auto* constants = reduction.Update({ velocity, { static_cast<float>(width), static_cast<float>(height), 0, 0 } });
		context->CSSetConstantBuffers(0, 1, &constants);
		passes.Run(horizontal.get(), { motion }, { strips->uav.get() }, grid, height, 8, "PostProcessing::MotionHorizontal");
		passes.Run(vertical.get(), { strips->srv.get() }, { tiles->uav.get() }, grid, grid, 8, "PostProcessing::MotionVertical");
		passes.Run(neighbor.get(), { tiles->srv.get() }, { neighbors->uav.get() }, grid, grid, 8, "PostProcessing::MotionNeighbor");
		constants = blur.Update({ velocity, 2 * settings.SampleCount });
		context->CSSetConstantBuffers(0, 1, &constants);
		context->CSSetSamplers(0, 2, samplers);
		passes.Run(filter.get(), { scene, motion, neighbors->srv.get(), depth }, { output->uav.get() }, width, height, 8, "PostProcessing::MotionBlur");
		return output->srv.get();
	}
}
