#include "ObjectMap.h"

#include "Render/Annotation.h"
#include "Render/ComputeScope.h"
#include "Render/Engine.h"
#include "Render/FrameState.h"
#include "Render/Occlusion/OccluderScene.h"
#include "TopDownMap.h"
#include "Utils/CSUtil.h"
#include "World/Sky.h"

namespace cs::features::grass_optimizations
{
	namespace
	{
		constexpr std::uint32_t kMapSize = 2048;
		constexpr std::uint32_t kPreviewSize = 512;
		// The largest half float: no surface, so nothing to clip.
		constexpr float kNoSurface = 65504.0f;
		// Smaller objects cannot hold most of a clump.
		constexpr float kMinObjectRadius = 32.0f;
		constexpr const wchar_t* kMapShader = L"Data\\Shaders\\FO4\\GrassOptimizations\\ObjectMapPS.hlsl";
	}

	void ObjectMap::Create(ID3D11Device* a_device)
	{
		_oneSided = util::RequireShaderAs<ID3D11PixelShader>("GrassOptimizations/ObjectMap.PS", kMapShader);
		_twoSided = util::RequireShaderAs<ID3D11PixelShader>("GrassOptimizations/ObjectMapTwoSided.PS", kMapShader, { { "TWO_SIDED", "" } });
		_previewShader = util::RequireComputeShader("GrassOptimizations/ObjectMapPreview.CS", L"Data\\Shaders\\FO4\\GrassOptimizations\\ObjectMapPreviewCS.hlsl");
		D3D11_RASTERIZER_DESC raster{};
		raster.FillMode = D3D11_FILL_SOLID;
		raster.CullMode = D3D11_CULL_NONE;
		// Game meshes wind counterclockwise seen from outside.
		raster.FrontCounterClockwise = TRUE;
		raster.DepthClipEnable = TRUE;
		DX::ThrowIfFailed(a_device->CreateRasterizerState(&raster, _rasterizer.put()));
		_preview.Create(a_device, kPreviewSize, kPreviewSize, "GrassOptimizations/ObjectMapPreview");
		_device.copy_from(a_device);
	}

	void ObjectMap::Update()
	{
		const auto cells = engine::GetLoadedCells();
		if (!cells || engine::IsInterior())
			return Release();
		// A world jump re-walks the attached cells, as Skylighting does.
		if (render::GetFrameState().HasReset(render::kWorldAnchoredResets))
			engine::RequestOccluderSceneRebuild();
		engine::RequestOccluderScene(engine::OccluderConsumer::kGrassOptimizations, { .minOccluderRadius = kMinObjectRadius });
		auto* context = engine::GetImmediateContext();
		if (!engine::OccluderSceneActive() || !context)
			return;

		const Source source{ engine::OccluderSceneRevision(), *cells };
		if (_drawn == source)
			return;
		_drawn.reset();
		if (!_targets) {
			auto targets = std::make_unique<Targets>();
			targets->land.Create(_device.get(), "GrassOptimizations/ObjectMap.Land", kMapSize);
			targets->objects.Create(_device.get(), "GrassOptimizations/ObjectMap.Objects", kMapSize);
			targets->distance = buffer::CreateRenderSizeTexture(kMapSize, kMapSize, DXGI_FORMAT_R16_FLOAT,
				D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, "GrassOptimizations/ObjectMap.Distance");
			_targets = std::move(targets);
		}
		Draw(context, *cells);
		_drawn = source;
		_redraws.fetch_add(1, std::memory_order_relaxed);
	}

	void ObjectMap::Draw(ID3D11DeviceContext* a_context, const engine::LoadedCells& a_cells)
	{
		const render::annotation::ScopedEvent event{ "GrassOptimizations::ObjectMap" };
		const auto land = _targets->land.Target();
		const auto objects = _targets->objects.Target();
		constexpr float kClear[4]{ kNoSurface };
		a_context->ClearDepthStencilView(land.depthView, D3D11_CLEAR_DEPTH, 1.0f, 0);
		a_context->ClearDepthStencilView(objects.depthView, D3D11_CLEAR_DEPTH, 1.0f, 0);
		a_context->ClearRenderTargetView(_targets->distance->rtv.get(), kClear);

		const auto prepare = [&](MapSide a_side) {
			auto draw = DrawTopDown(a_side, a_cells.centerX, a_cells.centerY, a_cells.halfSize, kMapSize);
			draw.policy = { .minOccluderRadius = kMinObjectRadius };
			draw.rasterizer = _rasterizer.get();
			return draw;
		};
		auto landDraw = prepare(MapSide::kAbove);
		landDraw.classes = engine::BatchClassBit(engine::BatchClass::kLandscape);
		landDraw.depth = land.depthView;
		engine::DrawOccluderScene(landDraw);

		ID3D11ShaderResourceView* const views[]{ land.depthSRV };
		auto draw = prepare(MapSide::kBelow);
		draw.classes = engine::BatchClassBit(engine::BatchClass::kPlain) | engine::BatchClassBit(engine::BatchClass::kMergeInstanced);
		draw.depth = objects.depthView;
		draw.color = _targets->distance->rtv.get();
		draw.pixelShader = _oneSided.get();
		draw.twoSidedPixelShader = _twoSided.get();
		draw.pixelViews = views;
		engine::DrawOccluderScene(draw);
	}

	void ObjectMap::Release() noexcept
	{
		engine::DropOccluderScene(engine::OccluderConsumer::kGrassOptimizations);
		_drawn.reset();
		_targets.reset();
		_preview.Invalidate();
	}

	std::optional<ObjectMap::View> ObjectMap::GetView() const noexcept
	{
		if (!_drawn)
			return std::nullopt;
		const auto& cells = _drawn->cells;
		return View{ .distance = _targets->distance->srv.get(),
			.origin = { cells.centerX - cells.halfSize, cells.centerY - cells.halfSize },
			.texelsPerUnit = static_cast<float>(kMapSize) / (2.0f * cells.halfSize) };
	}

	void ObjectMap::DrawPreview(ID3D11DeviceContext* a_context)
	{
		if (!_drawn || !a_context)
			return;
		const render::annotation::ScopedEvent event{ "GrassOptimizations::ObjectMapPreview" };
		const ComputeScope scope{ a_context, 1, 0, 1, 0 };
		_preview.Convert(a_context, _previewShader.get(), _targets->distance->srv.get());
	}
}
