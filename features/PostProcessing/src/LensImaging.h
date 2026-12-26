#pragma once

#include "PostProcessingValues.h"

#include <d3d11.h>
#include <memory>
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

	class LensImaging
	{
	public:
		static float MinimumFNumber(int a_preset) noexcept;
		LensImaging(ID3D11Device* device, UINT width, UINT height, bool highlights);
		bool HasHighlights() const noexcept;
		~LensImaging();
		void Draw(ID3D11DeviceContext* context, const LensSettings& optics, const Settings& settings,
			ID3D11ShaderResourceView* scene, ID3D11ShaderResourceView* adaptation, ID3D11Buffer* meter, float dt);
		ID3D11ShaderResourceView* Map() const;
		void Bind(ID3D11DeviceContext* context) const;
		static void Clear(ID3D11DeviceContext* context);

	private:
		struct Pipeline;
		std::unique_ptr<Pipeline> _pipeline;
	};
}
