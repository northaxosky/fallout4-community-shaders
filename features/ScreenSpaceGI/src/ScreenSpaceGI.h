#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "NativeAO.h"
#include "Render/Engine.h"
#include "ScreenSpaceGIConstants.h"
#include "ScreenSpaceGISettings.h"
#include "ShaderDefines.h"
#include "Utils/CSBuffer.h"

#include <array>
#include <atomic>
#include <memory>
#include <optional>

namespace cs::features
{
	class ScreenSpaceGI :
		public ShaderFeature<ssgi::kShaderDefines>
	{
	public:
		static ScreenSpaceGI* GetSingleton();
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;
		std::string_view GetName() const override { return "ScreenSpaceGI"; }
		LightingSwitch LightingInput() const noexcept override { return &render::PresetLighting::occlusion; }
		std::string_view GetDisplayName() const override { return "Screen Space GI"; }
		std::string GetCategory() const override { return FeatureCategories::kLighting; }
		std::string GetFeatureSummary() const override { return "Screen-space ambient occlusion and indirect lighting."; }
		void Load() override;
		void Prepass() override;
		void OnEnabledChanged(bool) noexcept override { QueueReset("enabled_changed"); }
		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device*) override;
		void DrawSettings() override;
		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink&) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		using Settings = ssgi_settings::Settings;

	private:
		using SSGICB = ssgi::Constants;

		using ConsumerCB = ssgi::ConsumerCB;
		using Texture = std::unique_ptr<cs::buffer::Texture2D>;
		using TexturePair = std::array<Texture, 2>;
		struct MipTexture
		{
			Texture texture;
			std::array<winrt::com_ptr<ID3D11UnorderedAccessView>, 5> uavs;
		};
		struct Resources
		{
			MipTexture depth, radiance, normals;
			Texture normalGloss, diffuse, radianceTemp, previousGeometry, aoOutput;
			TexturePair ao, luma, chroma, specular, accumulation;
			bool normalGlossSpecular = false;
		};

		void OnSettingsChanged(const Settings& a_previous);
		bool EnsureResources();
		void EnsurePrepareResources(Resources&, UINT, UINT);
		bool CompileShaders();
		void UpdateConstants(const cs::engine::WorldCameraRecord&, UINT, UINT);
		void QueueReset(const char*) noexcept;
		void OnPostDeferredLights();
		void ApplyVanillaSSAO() noexcept;
		void BindComposition(ID3D11DeviceContext*);
		void UpdateConsumer(bool a_enabled, bool a_tiled);
		FeatureDebugTexture GetOcclusionDebugTexture() const;

		settings::LiveSettings<ssgi_settings::kSchema> _live{ { .finalize = [this](const Settings& a_previous) { OnSettingsChanged(a_previous); } } };
		const Settings& _settings = _live.Get();
		// The preset must never mutate the live settings or their saved defaults.
		Settings _working{};
		bool _compiled = false;
		bool _presetGI = false;
		bool _rejectSelf = false;
		bool _complexAO = true;
		int _sourceMip = -1;
		std::atomic<float> _indirect{ 0 };
		std::atomic_bool _bounce{ false }, _blur{ false }, _temporal{ false };
		std::atomic_uint32_t _workingWidth{ 0 }, _workingHeight{ 0 };
		std::atomic_int _resolution{ 1 };
		void ResolveLighting();
		Resources _textures;
		std::unique_ptr<cs::buffer::ConstantBuffer> _constants, _consumer;
		std::optional<ConsumerCB> _consumerData;
		winrt::com_ptr<ID3D11ShaderResourceView> _noise;
		winrt::com_ptr<ID3D11ComputeShader> _prepare;
		std::array<winrt::com_ptr<ID3D11ComputeShader>, 7> _shaders;
		DirectX::XMFLOAT4X4 _previousViewInverse{};
		ssgi::NativeAOControl _nativeAO;
		std::atomic_bool _resourcesReady{ false }, _produced{ false };
		std::atomic_bool _recompile{ true }, _queuedReset{ true };
		std::atomic_bool _tiled{ false }, _cameraReady{ false }, _failed{ false };
		std::atomic_bool _tiledAvailable{ false }, _motionAvailable{ false }, _historyUsed{ false };
		std::atomic_bool _vanillaSSAOApplied{ false };
		std::array<std::atomic<float>, 3> _origin{}, _previousOrigin{};
		std::atomic<const char*> _resetReason{ "first_frame" };
		std::atomic_uint32_t _resetCount{ 0 }, _binds{ 0 }, _repeats{ 0 };
		UINT _width{}, _height{}, _generation{}, _lastFrame{};
		UINT _lastFrameSize[2]{};
		UINT _lastAO{}, _lastGI{}, _lastAccum{}, _outputAO{}, _outputGI{};
		bool _hasFrame = false;
	};
}
