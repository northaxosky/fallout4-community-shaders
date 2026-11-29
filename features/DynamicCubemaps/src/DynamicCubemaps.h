#pragma once

#include "DynamicCubemapsSettings.h"

#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/RgbaPreview.h"
#include "Render/SubstrateSlots.h"
#include "ShaderDefines.h"

#include <DirectXMath.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include <winrt/base.h>

struct ID3D11Buffer;
struct ID3D11ComputeShader;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Resource;
struct ID3D11SamplerState;
struct ID3D11ShaderResourceView;
struct ID3D11Texture2D;
struct ID3D11UnorderedAccessView;

namespace cs::features
{
	class DynamicCubemaps :
		public ShaderFeature<dc::kShaderDefines>
	{
	public:
		enum class DebugVisualization : std::uint32_t
		{
			kOff,
			kCaptureInput,
			kFilteredReflections,
			kDirectionCube,
			kEngineCube
		};

		using Settings = dynamic_cubemaps::Settings;

		static DynamicCubemaps* GetSingleton();

		std::string_view GetName() const override { return "DynamicCubemaps"; }
		std::string_view GetDisplayName() const override { return "Dynamic Cubemaps"; }
		std::string GetCategory() const override { return FeatureCategories::kMaterials; }
		std::string GetFeatureSummary() const override
		{
			return "Real-time environment mapping and reflections.";
		}

		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void Prepass() override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void DrawSettings() override;

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		void SetDebugView(std::string_view a_view) noexcept override;
		FullscreenDebugData GetFullscreenDebugData() const noexcept override;

		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;

		// Null unless enabled, operational and published, so consumers fail neutral.
		ID3D11ShaderResourceView* GetEnvironmentSRV() const noexcept;
		// The environment cube stands in while reflections are inactive.
		ID3D11ShaderResourceView* GetReflectionsSRV() const noexcept;
		// Null under the engine-cube view, so live envmaps fall back to stock.
		ID3D11ShaderResourceView* GetSharpReflectionsSRV() const noexcept;
		// Bumps when a reflections capture that restarted its history is published.
		std::uint32_t GetReflectionsGeneration() const noexcept { return _reflectionsGeneration.load(std::memory_order_acquire); }

	private:
		std::string_view GetRegistrationFailureMessage() const override;
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		static constexpr std::uint32_t kCubemapSize = 256;
		static constexpr std::uint32_t kMipLevels = 9;
		static constexpr std::uint32_t kBc6hMipLevels = kMipLevels;
		// Mips down to one block (4x4 texels) encode into the quarter-size scratch.
		static constexpr std::uint32_t kBc6hScratchMipLevels = 7;
		static constexpr std::uint32_t kWaterDrawHysteresisFrames = 30;
		static constexpr std::uint32_t kPreviewWidth = 512;
		static constexpr std::uint32_t kPreviewHeight = 256;
		// Water's CubeMapTex and the SSLR water march's SkyReflectionTex.
		static constexpr std::uint32_t kEngineCubePSSlot = cs::render::kDynamicCubemapsSlot.first + 2;

		struct CubeTexture
		{
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
			winrt::com_ptr<ID3D11UnorderedAccessView> mip0Uav;
			std::array<winrt::com_ptr<ID3D11UnorderedAccessView>, kMipLevels> mipUavs;
		};

		struct CaptureStream
		{
			CubeTexture color;
			CubeTexture raw;
			CubeTexture position;
		};

		struct CompressedCube
		{
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
		};

		struct alignas(16) UpdateCubemapCB
		{
			DirectX::XMFLOAT3 CameraPreviousPosAdjust;
			std::uint32_t CaptureIndex = 0;
			float CaptureDeltaTime = 0.0f;
			std::uint32_t ResetCapture = 0;
			std::uint32_t pad0[2]{};
			DirectX::XMFLOAT4 CaptureCameraOrigin{};
		};
		static_assert(sizeof(UpdateCubemapCB) == 48);

		struct alignas(16) PrepareCaptureCB
		{
			DirectX::XMFLOAT4X4 InvProj;
		};

		struct alignas(16) CaptureLightingState
		{
			float ReferenceLuminance = 0.0f;
			std::uint32_t PendingResetMask = 0;
			std::uint32_t Reset = 0;
			std::uint32_t Initialized = 0;
		};

		struct alignas(16) SpecularMapFilterSettingsCB
		{
			float roughness = 0.0f;
			float pad[3]{};
		};

		struct alignas(16) BC6HEncodeCB
		{
			std::uint32_t textureSizeInBlocksX = 0;
			std::uint32_t textureSizeInBlocksY = 0;
			std::uint32_t mipLevel = 0;
			std::uint32_t pad = 0;
		};

		enum class NextTask : std::uint32_t
		{
			kCaptureInferAndIrradianceA,
			kIrradianceBA,
			kIrradianceBBAndBC6H,
			kCaptureInferAndIrradianceA2,
			kIrradianceBA2,
			kIrradianceBBAndBC6H2
		};

		DynamicCubemaps() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }
		void PublishSettings() noexcept;
		void PostDeferred();
		void BindComposition(ID3D11DeviceContext* a_context);
		void BindImageSpace(ID3D11DeviceContext* a_context);
		void ResolveReflectionMode();
		void UpdateCubemap();
		void UpdateCubemapCapture(bool a_reflections);
		void Inference(bool a_reflections);
		void Irradiance(
			std::uint32_t a_startLevel,
			std::uint32_t a_endLevel,
			bool a_doSetup);
		void CompressToBC6H(bool a_reflections);
		bool WaterRecentlyDrew() const noexcept;
		void RenderCubemapPreview();
		FeatureDebugTexture GetCubemapDebugTexture() const;
		bool CreateResources(ID3D11Device* a_device);
		void ResetCapture();
		void ResetReflections();

		CaptureStream& Stream(bool a_reflections);
		ID3D11ComputeShader* UpdateShader(bool a_reflections) const;
		ID3D11ComputeShader* InferShader(bool a_reflections) const;
		bool Operational() const noexcept;
		ID3D11ShaderResourceView* PublishedSRV(bool a_reflections, bool a_sharp = false) const noexcept;

		std::atomic_bool _resourcesReady{ false };
		std::atomic_bool _enabledSSR{ true };
		std::atomic_bool _engineCubeLod{ true };
		std::atomic_bool _queuedReset{ false };
		std::atomic_bool _activeReflections{ false };
		std::atomic_bool _fakeReflections{ false };
		std::atomic_uint32_t _reflectionsGeneration{ 0 };
		std::atomic_bool _engineReflectionCube{ false };
		std::atomic_bool _cameraReadyLastFrame{ false };
		std::array<std::atomic_bool, 2> _cubemapValid{};
		std::array<std::atomic_bool, 2> _bc6hValid{};
		std::atomic_uint32_t _waterFrame{ UINT32_MAX };
		std::atomic_uint32_t _captureSourceWidth{ 0 };
		std::atomic_uint32_t _captureSourceHeight{ 0 };
		std::atomic_uint32_t _captureSourceFormat{ 0 };
		std::atomic_uint64_t _dispatchCount{ 0 };
		std::atomic_uint64_t _compressionDispatchCount{ 0 };
		std::atomic_uint64_t _previewDispatchCount{ 0 };
		std::atomic_uint64_t _repeatCallbacks{ 0 };
		std::atomic<DebugVisualization> _debugVisualization{
			DebugVisualization::kOff
		};
		settings::LiveSettings<dynamic_cubemaps::kSchema> _live{ { .finalize = [this](const Settings&) { PublishSettings(); } } };
		const Settings& _settings = _live.Get();

		CaptureStream _baseStream;
		CaptureStream _reflectionsStream;
		CubeTexture _inferred;
		CubeTexture _filtered;
		CubeTexture _environment;
		CubeTexture _reflections;
		CubeTexture _environmentSharp;
		CubeTexture _reflectionsSharp;
		CubeTexture _preparedPosition;
		CubeTexture _preparedColor;
		CubeTexture _preparedUV;
		winrt::com_ptr<ID3D11ShaderResourceView> _preparedPositionArraySRV;
		winrt::com_ptr<ID3D11ShaderResourceView> _preparedColorArraySRV;
		winrt::com_ptr<ID3D11ShaderResourceView> _preparedUVArraySRV;
		CompressedCube _environmentBC6H;
		CompressedCube _reflectionsBC6H;
		winrt::com_ptr<ID3D11ShaderResourceView> _filteredArraySRV;
		winrt::com_ptr<ID3D11Texture2D> _bc6hScratchTexture;
		winrt::com_ptr<ID3D11Texture2D> _bc6hTailScratchTexture;
		std::array<
			winrt::com_ptr<ID3D11UnorderedAccessView>,
			kBc6hMipLevels>
			_bc6hScratchUAVs;
		winrt::com_ptr<ID3D11Buffer> _lightingStateBuffer;
		winrt::com_ptr<ID3D11UnorderedAccessView> _lightingStateUAV;
		cs::render::RgbaPreview _preview;

		winrt::com_ptr<ID3D11Resource> _defaultCubemapResource;
		winrt::com_ptr<ID3D11ShaderResourceView> _defaultCubemap;
		winrt::com_ptr<ID3D11SamplerState> _computeSampler;
		winrt::com_ptr<ID3D11Buffer> _updateBuffer;
		winrt::com_ptr<ID3D11Buffer> _prepareBuffer;
		winrt::com_ptr<ID3D11Buffer> _filterBuffer;
		winrt::com_ptr<ID3D11Buffer> _bc6hBuffer;
		winrt::com_ptr<ID3D11ComputeShader> _detectLightingCS;
		winrt::com_ptr<ID3D11ComputeShader> _prepareCS;
		winrt::com_ptr<ID3D11ComputeShader> _prepareReflectionsCS;
		winrt::com_ptr<ID3D11ComputeShader> _updateCS;
		winrt::com_ptr<ID3D11ComputeShader> _updateReflectionsCS;
		winrt::com_ptr<ID3D11ComputeShader> _updateFakeReflectionsCS;
		winrt::com_ptr<ID3D11ComputeShader> _inferCS;
		winrt::com_ptr<ID3D11ComputeShader> _inferReflectionsCS;
		winrt::com_ptr<ID3D11ComputeShader> _inferFakeReflectionsCS;
		winrt::com_ptr<ID3D11ComputeShader> _irradianceCS;
		winrt::com_ptr<ID3D11ComputeShader> _bc6hEncodeCS;
		winrt::com_ptr<ID3D11ComputeShader> _previewCS;

		std::atomic<NextTask> _nextTask{
			NextTask::kCaptureInferAndIrradianceA
		};
		std::array<bool, 2> _resetCapture{ true, true };
		// The capture in flight consumed a reset; set at capture, spent at publish.
		std::array<bool, 2> _resetCaptured{};
		std::array<DirectX::XMFLOAT3, 2> _cameraPreviousPosAdjust{};
		std::array<double, 2> _previousCaptureTime{};
		float _previousHoursPassed = 0.0f;
		std::uint32_t _lastCallbackFrame = 0;
		bool _lastCallbackFrameValid = false;
	};
}