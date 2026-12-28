#pragma once

#include "Render/Occlusion/PrecipitationOcclusion.h"
#include "Render/RgbaPreview.h"
#include "Utils/CSBuffer.h"
#include "World/LoadedCells.h"

#include <DirectXMath.h>
#include <d3d11.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

#include <winrt/base.h>

namespace cs::features::grass_optimizations
{
	// Top-down map from the land up to the first object surface; render thread.
	class ObjectMap
	{
	public:
		struct View
		{
			// Land to surface in units; negative where a back face comes first.
			ID3D11ShaderResourceView* distance = nullptr;
			// World position of texel (0, 0); texels grow with world x and y.
			DirectX::XMFLOAT2 origin{};
			float texelsPerUnit = 0.0f;
		};

		// Throws when a shader or state cannot be created.
		void Create(ID3D11Device* a_device);
		// Each world frame that clips grass; redraws only what changed.
		void Update();
		// Lets go of the scene and the textures; safe to repeat.
		void Release() noexcept;
		// Empty until the scene has been drawn.
		[[nodiscard]] std::optional<View> GetView() const noexcept;

		void DrawPreview(ID3D11DeviceContext* a_context);
		void InvalidatePreview() noexcept { _preview.Invalidate(); }
		[[nodiscard]] FeatureDebugTexture GetPreview() const noexcept { return _preview.GetDebugTexture("The object map is not drawn."); }

		// Any thread.
		[[nodiscard]] std::uint64_t Redraws() const noexcept { return _redraws.load(std::memory_order_relaxed); }

	private:
		struct Targets
		{
			engine::OcclusionDepthMap land;
			engine::OcclusionDepthMap objects;
			std::unique_ptr<buffer::Texture2D> distance;
		};

		// What the drawn map depends on.
		struct Source
		{
			std::uint64_t sceneRevision = 0;
			engine::LoadedCells cells;

			[[nodiscard]] bool operator==(const Source&) const noexcept = default;
		};

		void Draw(ID3D11DeviceContext* a_context, const engine::LoadedCells& a_cells);

		winrt::com_ptr<ID3D11Device> _device;
		winrt::com_ptr<ID3D11PixelShader> _oneSided;
		winrt::com_ptr<ID3D11PixelShader> _twoSided;
		winrt::com_ptr<ID3D11RasterizerState> _rasterizer;
		winrt::com_ptr<ID3D11ComputeShader> _previewShader;
		std::unique_ptr<Targets> _targets;
		std::optional<Source> _drawn;
		render::RgbaPreview _preview;
		std::atomic<std::uint64_t> _redraws{ 0 };
	};
}
