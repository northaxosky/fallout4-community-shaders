#pragma once

#include "PostProcessingValues.h"

#include <d3d11.h>
#include <memory>
#include <string_view>
#include <winrt/base.h>

namespace cs::features::post_processing
{
	struct LensSettings
	{
		int LensPreset = 0;
		float FNumber = 5.6f;
		int ApertureBlades = 0;
		float ApertureRotation = 0;
		float FocusDistanceM = 0;
		float ZoomPosition = 0;
		float focalLengthMM = 0;
		float sensorWidthMM = 0;
		float roundness = 0;

		bool operator==(const LensSettings&) const = default;
	};

	// The meter and local constants live through the cinematic draw. The
	// deferred list retains its own references to the game's PS inputs.
	struct LensExposure
	{
		ID3D11ShaderResourceView* adaptation;
		ID3D11Buffer* meter;
		ID3D11Buffer* local;

		void BindGame(ID3D11DeviceContext* context, ID3D11DeviceContext* commands) const
		{
			winrt::com_ptr<ID3D11ShaderResourceView> average;
			winrt::com_ptr<ID3D11Buffer> cinematic;
			context->PSGetShaderResources(2, 1, average.put());
			context->PSGetConstantBuffers(2, 1, cinematic.put());
			// Only a complete t2/b2 pair enables the game-specific route.
			auto* image = cinematic ? average.get() : nullptr;
			auto* parameters = cinematic.get();
			ID3D11Buffer* settings[]{ local, adaptation ? meter : nullptr };
			commands->CSSetShaderResources(7, 1, &image);
			commands->CSSetConstantBuffers(3, 1, &parameters);
			commands->CSSetConstantBuffers(8, 2, settings);
		}
	};

	class LensImaging
	{
	public:
		static constexpr std::string_view kPassName = "PostProcessing::PhysicalLens";

		static float MinimumFNumber(int a_preset) noexcept;
		LensImaging(ID3D11Device* device, UINT width, UINT height, bool highlights);
		bool HasHighlights() const noexcept;
		~LensImaging();
		void Draw(ID3D11DeviceContext* context, const LensSettings& optics, const Settings& settings,
			ID3D11ShaderResourceView* scene, const LensExposure& exposure, float dt);
		ID3D11ShaderResourceView* Map() const;
		void Bind(ID3D11DeviceContext* context) const;
		static void Clear(ID3D11DeviceContext* context);

	private:
		struct Pipeline;
		std::unique_ptr<Pipeline> _pipeline;
	};
}
