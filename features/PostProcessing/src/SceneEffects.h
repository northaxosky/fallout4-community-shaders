#pragma once

#include "Bloom.h"
#include "CompositeTarget.h"
#include "DebugView.h"
#include "DepthOfField.h"
#include "FlareConvolution.h"
#include "LensImaging.h"
#include "MotionBlur.h"
#include "PhysicalGlare.h"
#include "PostProcessingValues.h"
#include "Render/ComputePasses.h"
#include "Telemetry/Telemetry.h"

#include <d3d11_1.h>

#include <atomic>

namespace cs::features::post_processing
{
	class SceneEffects
	{
	public:
		explicit SceneEffects(ID3D11Device* a_device);
		// True only if this frame includes the custom depth-of-field result.
		bool Bind(ID3D11DeviceContext* a_context, const Settings& a_settings, render::Extent a_camera);
		void RestoreTarget(ID3D11DeviceContext* a_context);
		static void UseGameInputs(ID3D11DeviceContext* a_context) noexcept;
		void CollectTelemetry(telemetry::Sink& a_sink) const;
		enum class Buffer
		{
			Luminance,
			BloomSource,
			Bloom,
			CoC,
			NearField,
			FarField,
			DepthBlur,
			FlareSource,
			FlareBlur,
			FlareFFT,
			Reflections,
			PackedGlare,
			Glare
		};
		FeatureDebugTexture Preview(Buffer buffer) const;
		float FocusMetres()
		{
			_focusRequested = true;
			return _focusMetres.load();
		}
		ExposureReading Exposure(bool automatic)
		{
			if (automatic)
				_readRequested = true;
			return _exposure.load();
		}

	private:
		FeatureDebugTexture LogLuminance() const;
		static winrt::com_ptr<ID3D11ComputeShader> Compile(ID3D11Device* a_device, const wchar_t* a_file, const char* a_entry, const char* a_name);

		struct LocalExposure
		{
			explicit LocalExposure(ID3D11Device* a_device);
			void Draw(ID3D11DeviceContext* a_context, render::ComputePasses& a_passes, ID3D11ShaderResourceView* a_scene, const Settings& a_settings, UINT a_width, UINT a_height);
			void Resize(ID3D11DeviceContext* a_context, UINT a_width, UINT a_height);

			struct alignas(16) Constants
			{
				float manualExposure, strength, highlightContrast, shadowContrast;
				float detailStrength, baseBlend, blurRadius, middleGreyBias;
				float highlightThreshold, shadowThreshold, highlightThresholdStrength, shadowThresholdStrength;
				UINT inputWidth, inputHeight, blurredWidth, blurredHeight;
				float logLuminanceMin, logLuminanceMax;
				float padding[2]{};
			};
			static_assert(sizeof(Constants) == 80 && offsetof(Constants, inputWidth) == 48 && offsetof(Constants, logLuminanceMin) == 64);

			buffer::CachedConstantBuffer<Constants> constants;
			winrt::com_ptr<ID3D11ComputeShader> setup, downsample, horizontal, vertical, grid;
			winrt::com_ptr<ID3D11SamplerState> mirror;
			static constexpr UINT kTile = 64;
			static constexpr UINT kDepth = 32;
			std::array<std::unique_ptr<buffer::Texture2D>, kLocalExposureBlurMip + 1> levels;
			std::unique_ptr<buffer::Texture2D> temp, blurred;
			std::unique_ptr<buffer::Texture3D> moments;
			UINT blurMip{};
			bool hasBase{};
		};

		static void BindLocal(ID3D11DeviceContext* a_context, const LocalExposure* a_local);
		std::unique_ptr<LocalExposure> _local;
		bool _localReady = false;
		std::atomic<UINT> _localFrames{};
		std::atomic_bool _localActive{};

		// Matches AutoExposureCB at CS b1 and PostCompositeData at PS b3.
		struct Meter
		{
			std::array<float, 2> area, range;
			float lerp, compensation;
			float purkinjeStart{}, purkinjeMax{}, purkinjeStrength{};
			float target, radius, mix;
			float strength, imageSpace;
			UINT vignetteApplied{}, extent{};
			DirectX::XMFLOAT4 flare;
		};
		static_assert(sizeof(Meter) == 80 && offsetof(Meter, flare) == 64 && offsetof(Meter, target) == 36 && offsetof(Meter, strength) == 48 && offsetof(Meter, imageSpace) == 52 && offsetof(Meter, vignetteApplied) == 56 && offsetof(Meter, extent) == 60);

		struct Flare
		{
			explicit Flare(ID3D11Device* a_device);
			ID3D11ShaderResourceView* Draw(ID3D11DeviceContext* a_context, render::ComputePasses& a_passes,
				ID3D11ShaderResourceView* a_scene, const Settings& a_settings, const CameraOptics& camera, UINT a_width, UINT a_height);

			std::unique_ptr<FlareConvolution> convolution;
			UINT resolution{}, rejected{};
			unsigned groups{};
			bool blurred{};
			buffer::CachedConstantBuffer<FlareParameters> constants;
			winrt::com_ptr<ID3D11ComputeShader> threshold, ghosts, down, up;
			winrt::com_ptr<ID3D11SamplerState> border;
			std::unique_ptr<buffer::Texture2D> bright, reflections, temp;
		};
		std::unique_ptr<PhysicalGlare> _glare;
		bool _glareUnavailable{};
		std::unique_ptr<LensImaging> _lens;
		bool _lensUnavailable{};
		struct Focus
		{
			struct Input
			{
				std::array<float, 2> uv;
				float distance;
				bool projected;
			};
			struct Constants
			{
				std::array<float, 2> uv;
				float manualKM, speed;
				UINT automatic, reset;
				float padding[2]{};
			};
			static_assert(sizeof(Constants) == 32 && offsetof(Constants, automatic) == 16);
			struct Sample
			{
				winrt::com_ptr<ID3D11Texture2D> texture;
				std::optional<UINT> frame;
			};
			explicit Focus(ID3D11Device* device);
			ID3D11ShaderResourceView* Update(ID3D11DeviceContext* ctx, const Settings& s, float dt, bool resized, bool readFocus);
			void Read(ID3D11DeviceContext* ctx, UINT frame);
			static std::optional<Input> Target(bool console, bool editing);
			bool looksMenu{};
			std::optional<Input> target;
			std::optional<UINT> last;
			FocusHistory history;
			std::array<Sample, 3> samples;
			winrt::com_ptr<ID3D11ComputeShader> shader;
			buffer::CachedConstantBuffer<Constants> constants;
			std::unique_ptr<buffer::Texture2D> current, previous;
		};
		std::unique_ptr<Focus> _resolver;
		std::atomic<float> _lensMetres{}, _focusMetres{};
		std::atomic_bool _focusRequested{};
		std::atomic<UINT> _focusSamples{};
		std::atomic_bool _targetActive{}, _looksMenu{};
		std::unique_ptr<DepthOfField> _focus;
		bool _focusUnavailable{};
		bool _focusApplied{};
		std::unique_ptr<MotionBlur> _motion;
		std::unique_ptr<Flare> _flare;
		std::atomic<UINT> _flareGroups{};
		ID3D11ShaderResourceView* _sceneViews[4]{};

		struct Vignette
		{
			DirectX::XMFLOAT4 lens, inverseSize;
		};
		static_assert(sizeof(Vignette) == 32);

		struct Bloom
		{
			float threshold, radius, coarse, current;
		};

		void Update(ID3D11DeviceContext* a_context, ID3D11Buffer* a_shared, ID3D11ShaderResourceView* a_scene, const Settings& a_settings, SceneHistory::MeterStep a_meterStep, const SceneHistory::Inputs& a_inputs, float a_deltaTime, const CameraOptics& a_optics);
		void Measure(ID3D11DeviceContext* a_context, render::ComputePasses& a_passes, ID3D11ShaderResourceView* a_scene, bool a_reset);
		void CreateBloom(ID3D11Device* a_device);
		void Blur(ID3D11DeviceContext* a_context, ID3D11Buffer* a_shared, ID3D11ShaderResourceView* a_scene, const Settings& a_settings, UINT a_levels);
		void ReadMeter(ID3D11DeviceContext* a_context, bool a_requested);

		winrt::com_ptr<ID3D11SamplerState> _bloomSampler;
		winrt::com_ptr<ID3D11ComputeShader> _histogram, _average;
		winrt::com_ptr<ID3D11VertexShader> _bloomVertex;
		winrt::com_ptr<ID3DDeviceContextState> _bloomState;
		Meter _currentMeter{};
		buffer::CachedConstantBuffer<Meter> _meter;
		buffer::CachedConstantBuffer<Bloom> _bloom, _coarsest;
		winrt::com_ptr<ID3D11ComputeShader> _vignette;
		buffer::CachedConstantBuffer<Vignette> _lensShape;
		std::unique_ptr<buffer::Texture2D> _vignetted;
		buffer::StructuredBuffer _bins{ buffer::StructuredBufferDesc<UINT>(256), 256 };
		buffer::StructuredBuffer _adaptation{ buffer::StructuredBufferDesc<float>(1), 1 };
		winrt::com_ptr<ID3D11Buffer> _staging;
		bool _pending = false;
		DXGI_FORMAT _format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		BloomPass _pyramid;
		UINT _width = 0, _height = 0;
		SceneHistory _history;
		// Non-owning views into this frame's pyramid and exposure buffer.
		ID3D11ShaderResourceView* _inputs[2]{};
		std::atomic<std::array<float, 2>> _meterRange{};
		std::atomic_bool _imageSpaceMeter{};
		std::atomic<float> _luminance{ -1.f };
		std::atomic_bool _readRequested{};
		std::atomic<ExposureReading> _exposure{};
		std::atomic<UINT> _measurements{}, _resets{}, _bloomFrames{};
	};
}
