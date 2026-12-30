#pragma once

#include "GrassWindConstants.h"
#include "Render/SharedDataLayout.h"
#include "Utils/CSBuffer.h"
#include "WindSettings.h"

#include <memory>

struct ID3D11DeviceContext;

namespace cs::features::wind
{
	// Gusts, flutter and storm waves for the grass drawn by the prepass.
	class GrassWind
	{
	public:
		void CreateResources();
		// Once per rendered frame; the eye is where the shader measures the front from.
		void Update(const Settings& a_settings, double a_seconds, const DirectX::XMFLOAT2& a_eye);
		void WriteSharedData(render::FO4SharedDataCB& a_fo4) const;
		void Bind(ID3D11DeviceContext* a_context) const;

	private:
		std::unique_ptr<buffer::ConstantBuffer> _buffer;
		GrassWindCB _constants{};
		float _swayScale = 1.0f;
		double _seconds = 0.0;

		// The engine's grass clock and the extra time storms add to it.
		double _clock = 0.0;
		double _stormExtra = 0.0;
		float _stormTime = 1.0f;
		float _stormTimePrevious = 1.0f;

		// The camera's travel along the gust front, in seconds of delay.
		double _frontDelay = 0.0;
		DirectX::XMFLOAT2 _eye{};
	};
}
