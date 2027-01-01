#include "LensImaging.h"

#include "Render/Annotation.h"
#include "Render/FrameState.h"
#include "Render/RendererContext.h"
#include "Render/ShaderInjection.h"
#include "Render/SubstrateSlots.h"
#include "Utils/CSBuffer.h"
#include "Utils/CSUtil.h"

#include "../../../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensCamera.h"
#include "../../../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensGhostWave.h"
#include "../../../extern/community-shaders-shared/src/Features/PostProcessing/PhysicalLensImagingGPU.h"

#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cs::features::post_processing
{
	namespace
	{
		// Zero focus means infinity.
		LensSettings NormaliseLens(LensSettings s)
		{
			constexpr float minimumFocus[]{ 0.5f, 0.4f, 0.85f, 0.7f, 0.5f, 0.5f };
			constexpr int zoom = PhysicalLensOptics::PresetCount;
			static_assert(std::size(minimumFocus) == zoom + 1);
			s.LensPreset = std::clamp(s.LensPreset, 0, zoom);
			const auto limit = [](float value, float low, float high, float fallback) {
				return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
			};
			const bool linked = s.focalLengthMM > 0;
			s.FNumber = limit(s.FNumber, linked ? 0.7f : LensImaging::MinimumFNumber(s.LensPreset), linked ? 32.f : 22.f, 5.6f);
			if (s.ApertureBlades)
				s.ApertureBlades = std::clamp(s.ApertureBlades, 3, 16);
			s.ApertureRotation = limit(s.ApertureRotation, -180, 180, 0);
			if (s.FocusDistanceM != 0)
				s.FocusDistanceM = limit(s.FocusDistanceM, linked ? 0.01f : minimumFocus[s.LensPreset], linked ? 10000.f : 1000.f, 0);
			s.ZoomPosition = s.LensPreset == zoom ? limit(s.ZoomPosition, 0, 1, 0) : 0;
			return s;
		}
	}

	float LensImaging::MinimumFNumber(int a_preset) noexcept
	{
		return a_preset == PhysicalLensOptics::PresetCount ? 2.91f : PhysicalLensOptics::GetPrescription(a_preset).minimumFNumber;
	}

	namespace
	{
		template <class T>
		winrt::com_ptr<T> Load(const wchar_t* file, const util::ShaderDefines& defines, const char* entry)
		{
			auto shader = util::CompileShaderAs<T>(file, defines, entry);
			if (!shader)
				throw std::runtime_error(std::format("Physical lens shader {} unavailable", entry));
			render::annotation::SetName(shader.get(), entry);
			return shader;
		}
	}

	struct LensImaging::Pipeline
	{
		using ConstantBuffer = buffer::ConstantBuffer;
		using Texture2D = buffer::Texture2D;
		using StructuredBuffer = buffer::StructuredBuffer;
		Pipeline(ID3D11Device* device, UINT width, UINT height, bool highlights);
		void Render(const Settings& settings, const LensSettings& lensSettings, ID3D11ShaderResourceView* scene,
			ID3D11ShaderResourceView* adaptation, ID3D11Buffer* meter, float dt);

		D3D11_TEXTURE2D_DESC inputDesc{};
		winrt::com_ptr<ID3D11DeviceContext> commands;
		winrt::com_ptr<ID3D11SamplerState> sampler;
		static constexpr unsigned SourceCount = PhysicalLensOptics::SourceCount, TileCount = 64 * 36, CandidateCount = 2 * TileCount;
		using Parameters = PhysicalLensOptics::Parameters;
		struct OpticalState
		{
			float fNumber = 5.6f, focusM = 0, rotation = 0, roundness = 0;
			float focalMM = 0;
			unsigned blades = 9;
			bool linked = false;
		} optical;
		float BladeCurvature() const { return optical.linked ? -1.f - optical.roundness : float(cachedImagingModel.minimumFNumber) / optical.fNumber; }
		PhysicalLensImaging::GPUParameters OpticalParameters(const Settings& settings) const;
		PhysicalLensOptics::Model cachedLens{};
		int cachedPreset = -1;
		float cachedFNumber = 0;
		float cachedCoating = -1;
		float cachedFocusDistance = -1, cachedZoom = -1, cachedFocalMM = -1;
		bool cachedLinked = false, configurationValid = true;
		unsigned cachedCameraBladeCount = 0;
		float cachedCameraRoundness = -1, cameraApertureExtent = 1;
		PhysicalLensImaging::Model cachedImagingModel{}, cachedCameraInfinity{};
		double projectionFocal = 0;
		unsigned cachedPathCount = 0;
		std::unique_ptr<ConstantBuffer> parameters;
		std::unique_ptr<StructuredBuffer> candidates, regions, sources, rays, paths, jobs, bundles, pupils;
		std::unique_ptr<StructuredBuffer> planTable, planStatus, planRequests;
		winrt::com_ptr<ID3D11Buffer> planArguments;
		winrt::com_ptr<ID3D11UnorderedAccessView> planArgumentsUAV;
		winrt::com_ptr<ID3D11ComputeShader> requestPlansCS, bakePlansCS;
		bool planningValid = false;
		float plannedSensorWidth = 0, plannedSensorHeight = 0;
		winrt::com_ptr<ID3D11Buffer> indirect, splatIndices;
		winrt::com_ptr<ID3D11UnorderedAccessView> indirectUAV;
		winrt::com_ptr<ID3D11ShaderResourceView> indirectSRV;
		std::unique_ptr<Texture2D> output, blueViolet;
		std::array<std::unique_ptr<Texture2D>, 3> areaLayers;
		std::array<std::unique_ptr<ConstantBuffer>, 9> areaParameters;
		std::unique_ptr<Texture2D> ghostDiffraction, ghostMaterial;
		std::unique_ptr<ConstantBuffer> ghostWaveParameters;
		std::array<winrt::com_ptr<ID3D11ComputeShader>, 4> ghostWaveShaders;
		PhysicalLensGhostWave::Parameters cachedGhostWave{};
		bool ghostWaveValid = false;
		unsigned lastGhostFrame = ~0u;
		bool UpdateGhostWave(const Settings& settings);
		std::array<winrt::com_ptr<ID3D11RenderTargetView>, 2> channelTargets;
		std::array<std::unique_ptr<ConstantBuffer>, 3> channelParameters;
		winrt::com_ptr<ID3D11ComputeShader> extractCS, prepareCS, splitCS, selectCS, jobsCS, expandCS, traceCS, shadeCS, reduceCS, resolveCS;
		winrt::com_ptr<ID3D11VertexShader> ghostVS;
		winrt::com_ptr<ID3D11PixelShader> ghostPS, ghostVioletPS, ghostAreaPS;
		winrt::com_ptr<ID3D11BlendState> additive;
		winrt::com_ptr<ID3D11RasterizerState> twoSided;
		bool recordedWork = false;
		bool outputReady = false;
		bool cameraReady = false, cameraValid = false;
		std::unique_ptr<Texture2D> cameraMap;
		std::unique_ptr<ConstantBuffer> cameraParameters, cameraTableParameters;
		winrt::com_ptr<ID3D11ComputeShader> cameraCS;
		PhysicalLensImaging::GPUParameters cachedCameraParameters{};
		PhysicalLensImaging::CameraTableParameters cachedCameraTable{};
		void UpdateCameraMapping(float aspect, const Settings& settings);
		bool waveReady = false, waveValid = false;
		std::array<std::unique_ptr<Texture2D>, 3> waveTextures;
		std::unique_ptr<Texture2D> waveMax, waveRadiance;
		std::unique_ptr<StructuredBuffer> waveWorkTiles;
		winrt::com_ptr<ID3D11Buffer> waveDispatch;
		winrt::com_ptr<ID3D11UnorderedAccessView> waveDispatchUAV;
		winrt::com_ptr<ID3D11ShaderResourceView> waveDispatchSRV;
		std::array<winrt::com_ptr<ID3D11ShaderResourceView>, 7> waveMaxMipSRVs;
		std::array<winrt::com_ptr<ID3D11UnorderedAccessView>, 7> waveMaxMipUAVs;
		std::unique_ptr<StructuredBuffer> waveKernel, waveSources, waveTiles;
		std::unique_ptr<ConstantBuffer> waveParameters;
		std::array<winrt::com_ptr<ID3D11ComputeShader>, 9> waveShaders;
		winrt::com_ptr<ID3D11ComputeShader> waveSourcesCS, waveTilesCS, waveTailCS;
		PhysicalLensImaging::GPUParameters cachedWaveOptics{};
		PhysicalLensImaging::DiffractionParameters cachedWaveParameters{};
		bool UpdateDiffraction(unsigned width, unsigned height, const Settings& settings);
	};

	LensImaging::Pipeline::Pipeline(ID3D11Device* device, UINT width, UINT height, bool highlights)
	{
		inputDesc.Width = width;
		inputDesc.Height = height;
		DX::ThrowIfFailed(device->CreateDeferredContext(0, commands.put()));
		cameraCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\trace.cs.hlsl", {}, "BuildCameraMaps");
		cameraParameters = std::make_unique<ConstantBuffer>(buffer::ConstantBufferDesc<PhysicalLensImaging::GPUParameters>());
		cameraParameters->SetName("PhysicalLens::ReverseOptics");
		cameraTableParameters = std::make_unique<ConstantBuffer>(buffer::ConstantBufferDesc<PhysicalLensImaging::CameraTableParameters>());
		cameraTableParameters->SetName("PhysicalLens::MappingParameters");
		D3D11_TEXTURE2D_DESC cameraDesc{};
		cameraDesc.Width = cachedCameraTable.width;
		cameraDesc.Height = cachedCameraTable.height;
		cameraDesc.ArraySize = 3;
		cameraDesc.MipLevels = 1;
		cameraDesc.SampleDesc.Count = 1;
		cameraDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		cameraDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		cameraMap = std::make_unique<Texture2D>(cameraDesc);
		render::annotation::SetName(cameraMap->resource.get(), "PhysicalLens::ChromaticMapping");
		D3D11_SHADER_RESOURCE_VIEW_DESC cameraSRV{};
		cameraSRV.Format = cameraDesc.Format;
		cameraSRV.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
		cameraSRV.Texture2DArray.MipLevels = 1;
		cameraSRV.Texture2DArray.ArraySize = 3;
		cameraMap->CreateSRV(cameraSRV);
		D3D11_UNORDERED_ACCESS_VIEW_DESC cameraUAV{};
		cameraUAV.Format = cameraDesc.Format;
		cameraUAV.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
		cameraUAV.Texture2DArray.ArraySize = 3;
		cameraMap->CreateUAV(cameraUAV);
		if (!highlights)
			return;
		extractCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensFlare\\flare.cs.hlsl", {}, "Extract");
		prepareCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensFlare\\flare.cs.hlsl", {}, "PrepareRegions");
		splitCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensFlare\\flare.cs.hlsl", {}, "ExtractLayers");
		selectCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensFlare\\flare.cs.hlsl", {}, "SelectSources");
		jobsCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensFlare\\flare.cs.hlsl", { { "PHYSICAL_LENS_AREA_LAYERS", "1" } }, "BuildJobs");
		expandCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\planning.cs.hlsl", {}, "ExpandCachedJobs");
		requestPlansCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\planning.cs.hlsl", {}, "RequestPlans");
		bakePlansCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\planning.cs.hlsl", {}, "BakeRequestedPlans");
		traceCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\beam.trace.cs.hlsl", { { "PHYSICAL_LENS_PLANNING", "1" } }, "TraceBeams");
		shadeCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\beam.trace.cs.hlsl", { { "PHYSICAL_LENS_AREA_LAYERS", "1" } }, "ShadeBeams");
		ghostWaveShaders[0] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\ghost_wave.cs.hlsl", {}, "BuildMaterial");
		ghostWaveShaders[1] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\ghost_wave.cs.hlsl", {}, "BuildField");
		ghostWaveShaders[2] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\ghost_wave.cs.hlsl", {}, "Transform");
		ghostWaveShaders[3] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\ghost_wave.cs.hlsl", {}, "Accumulate");
		reduceCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensFlare\\flare.cs.hlsl", { { "PHYSICAL_LENS_PLANNING", "1" } }, "ReduceGhosts");
		resolveCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\area.resolve.cs.hlsl", {}, "ResolveArea");
		// FO4 owns b5 for shared data. Move the spectral channel to b1 on both raster stages.
		ghostVS = Load<ID3D11VertexShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\beam.hlsl", { { "PHYSICAL_LENS_AREA_LAYERS", "1" }, { "b5", "b1" } }, "VSMain");
		ghostPS = Load<ID3D11PixelShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\beam.hlsl", { { "b5", "b1" } }, "PSMain");
		ghostVioletPS = Load<ID3D11PixelShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\beam.hlsl", { { "b5", "b1" } }, "PSPackedViolet");
		ghostAreaPS = Load<ID3D11PixelShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensFlare\\beam.hlsl", { { "b5", "b1" } }, "PSArea");
		waveShaders[0] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction_detail.cs.hlsl", {}, "BuildDetailedPupil");
		waveShaders[1] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction_detail.cs.hlsl", {}, "TransformDetailed");
		waveShaders[2] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction_detail.cs.hlsl", {}, "NormalizeDetailed");
		waveShaders[3] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction.cs.hlsl", {}, "PrefixTail");
		waveShaders[4] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction_amplitude.cs.hlsl", {}, "FilterAmplitudeSpectrum");
		waveShaders[5] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction.cs.hlsl", {}, "BuildCoreKernel");
		waveShaders[6] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction.cs.hlsl", {}, "BuildWaveMax");
		waveShaders[7] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction.cs.hlsl", {}, "ReduceWaveMax");
		waveShaders[8] = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction_detail.cs.hlsl", {}, "PrefixDetailed");
		waveSourcesCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensImaging\\diffraction_sources.cs.hlsl", {}, "BuildWaveSources");
		waveTilesCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\FO4\\PostProcessing\\PhysicalLensImaging\\diffraction_sources.cs.hlsl", {}, "BuildWaveTiles");
		waveTailCS = Load<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\diffraction_tail.cs.hlsl", {}, "BuildWaveTail");

		D3D11_TEXTURE2D_DESC edgeDesc{};
		edgeDesc.Width = edgeDesc.Height = PhysicalLensGhostWave::Size;
		edgeDesc.ArraySize = edgeDesc.SampleDesc.Count = 1;
		edgeDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		edgeDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
		edgeDesc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
		ghostDiffraction = std::make_unique<Texture2D>(edgeDesc);
		render::annotation::SetName(ghostDiffraction->resource.get(), "PhysicalLens::GhostWaveAtlas");
		D3D11_SHADER_RESOURCE_VIEW_DESC edgeSRV{};
		edgeSRV.Format = edgeDesc.Format;
		edgeSRV.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		edgeSRV.Texture2D.MipLevels = ~0u;
		ghostDiffraction->CreateSRV(edgeSRV);
		D3D11_UNORDERED_ACCESS_VIEW_DESC edgeUAV{};
		edgeUAV.Format = edgeDesc.Format;
		edgeUAV.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		ghostDiffraction->CreateUAV(edgeUAV);
		edgeDesc.MipLevels = edgeSRV.Texture2D.MipLevels = 1;
		edgeDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		edgeDesc.MiscFlags = 0;
		ghostMaterial = std::make_unique<Texture2D>(edgeDesc);
		render::annotation::SetName(ghostMaterial->resource.get(), "PhysicalLens::GhostPupilMaterial");
		ghostMaterial->CreateSRV(edgeSRV);
		ghostMaterial->CreateUAV(edgeUAV);
		ghostWaveParameters = std::make_unique<ConstantBuffer>(D3D11_BUFFER_DESC{ sizeof(PhysicalLensGhostWave::Parameters), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER });
		ghostWaveParameters->SetName("PhysicalLens::GhostWaveParameters");
		cameraReady = cameraValid = false;
		waveReady = waveValid = false;
		planningValid = false;
		ghostWaveValid = false;
		lastGhostFrame = ~0u;
		waveParameters = std::make_unique<ConstantBuffer>(buffer::ConstantBufferDesc<PhysicalLensImaging::DiffractionParameters>());
		waveParameters->SetName("PhysicalLens::DiffractionParameters");
		cameraDesc.Width = cameraDesc.Height = 512;
		for (unsigned index = 0; index < 3; ++index) {
			cameraDesc.Width = cameraDesc.Height = index == 1 ? 512 : 1024;
			waveTextures[index] = std::make_unique<Texture2D>(cameraDesc);
			render::annotation::SetName(waveTextures[index]->resource.get(), ("PhysicalLens::WaveScratch" + std::to_string(index)).c_str());
			waveTextures[index]->CreateSRV(cameraSRV);
			waveTextures[index]->CreateUAV(cameraUAV);
		}
		cameraDesc.Width = cameraDesc.Height = 64;
		cameraDesc.MipLevels = 7;
		cameraDesc.Format = DXGI_FORMAT_R32_FLOAT;
		waveMax = std::make_unique<Texture2D>(cameraDesc);
		render::annotation::SetName(waveMax->resource.get(), "PhysicalLens::WaveMaxDensity");
		cameraSRV.Format = cameraDesc.Format;
		cameraSRV.Texture2DArray.MipLevels = 7;
		waveMax->CreateSRV(cameraSRV);
		cameraSRV.Texture2DArray.MipLevels = 1;
		cameraUAV.Format = cameraDesc.Format;
		for (unsigned mip = 0; mip < 7; ++mip) {
			cameraSRV.Texture2DArray.MostDetailedMip = mip;
			cameraUAV.Texture2DArray.MipSlice = mip;
			waveMaxMipSRVs[mip] = nullptr;
			waveMaxMipUAVs[mip] = nullptr;
			DX::ThrowIfFailed(device->CreateShaderResourceView(waveMax->resource.get(), &cameraSRV, waveMaxMipSRVs[mip].put()));
			DX::ThrowIfFailed(device->CreateUnorderedAccessView(waveMax->resource.get(), &cameraUAV, waveMaxMipUAVs[mip].put()));
			render::annotation::SetName(waveMaxMipSRVs[mip].get(), ("PhysicalLens::WaveMaxDensity Mip " + std::to_string(mip) + " SRV").c_str());
			render::annotation::SetName(waveMaxMipUAVs[mip].get(), ("PhysicalLens::WaveMaxDensity Mip " + std::to_string(mip) + " UAV").c_str());
		}
		waveKernel = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 4>>(12, true, false), 12);
		waveKernel->SetName("PhysicalLens::DiffractionCore");
		waveKernel->CreateSRV();
		waveKernel->CreateUAV();
		waveSources = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 4>>(SourceCount * 7, true, false), SourceCount * 7);
		waveSources->SetName("PhysicalLens::DiffractionSources");
		waveSources->CreateSRV();
		waveSources->CreateUAV();
		D3D11_TEXTURE2D_DESC sourceDescription{};
		sourceDescription = inputDesc;
		unsigned waveTileCount = ((sourceDescription.Width + 15) / 16) * ((sourceDescription.Height + 15) / 16);
		waveTiles = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<unsigned>(waveTileCount, true, false), waveTileCount);
		waveTiles->SetName("PhysicalLens::DiffractionTiles");
		waveTiles->CreateSRV();
		waveTiles->CreateUAV();
		waveWorkTiles = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<unsigned>(waveTileCount, true, false), waveTileCount);
		waveWorkTiles->SetName("PhysicalLens::ActiveDiffractionTiles");
		waveWorkTiles->CreateSRV();
		waveWorkTiles->CreateUAV();
		D3D11_BUFFER_DESC dispatchDesc{};
		dispatchDesc.ByteWidth = 16;
		dispatchDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		dispatchDesc.MiscFlags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
		waveDispatch = nullptr;
		waveDispatchUAV = nullptr;
		waveDispatchSRV = nullptr;
		DX::ThrowIfFailed(device->CreateBuffer(&dispatchDesc, nullptr, waveDispatch.put()));
		render::annotation::SetName(waveDispatch.get(), "PhysicalLens::DiffractionDispatch");
		D3D11_UNORDERED_ACCESS_VIEW_DESC dispatchWrite{};
		dispatchWrite.Format = DXGI_FORMAT_R32_TYPELESS;
		dispatchWrite.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
		dispatchWrite.Buffer.NumElements = 4;
		dispatchWrite.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
		DX::ThrowIfFailed(device->CreateUnorderedAccessView(waveDispatch.get(), &dispatchWrite, waveDispatchUAV.put()));
		render::annotation::SetName(waveDispatchUAV.get(), "PhysicalLens::DiffractionDispatch UAV");
		D3D11_SHADER_RESOURCE_VIEW_DESC dispatchRead{};
		dispatchRead.Format = DXGI_FORMAT_R32_TYPELESS;
		dispatchRead.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
		dispatchRead.BufferEx.NumElements = 4;
		dispatchRead.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
		DX::ThrowIfFailed(device->CreateShaderResourceView(waveDispatch.get(), &dispatchRead, waveDispatchSRV.put()));
		render::annotation::SetName(waveDispatchSRV.get(), "PhysicalLens::DiffractionDispatch SRV");
		waveRadiance.reset();

		parameters = std::make_unique<ConstantBuffer>(buffer::ConstantBufferDesc<Parameters>());
		parameters->SetName("PhysicalLens::Parameters");
		candidates = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 8>>(CandidateCount, true, false), CandidateCount);
		candidates->SetName("PhysicalLens::Candidates");
		candidates->CreateUAV();
		regions = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 4>>(TileCount, true, false), TileCount);
		regions->SetName("PhysicalLens::Regions");
		regions->CreateUAV();
		regions->CreateSRV();
		sources = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 8>>(SourceCount, true, false), SourceCount);
		sources->SetName("PhysicalLens::Sources");
		sources->CreateSRV();
		sources->CreateUAV();
		constexpr unsigned rayCount = 6 * PhysicalLensOptics::PathsPerSource * 3 * PhysicalLensOptics::Vertices;
		paths = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<PhysicalLensOptics::GhostPath>(PhysicalLensOptics::MaxPaths, false, true), PhysicalLensOptics::MaxPaths);
		paths->SetName("PhysicalLens::Paths");
		paths->CreateSRV();
		jobs = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 8>>(SourceCount * PhysicalLensOptics::PathsPerSource, true, false), SourceCount * PhysicalLensOptics::PathsPerSource);
		jobs->SetName("PhysicalLens::VisibleJobs");
		jobs->CreateSRV();
		jobs->CreateUAV();
		const auto indices = PhysicalLensOptics::BeamIndices();
		D3D11_BUFFER_DESC indexDesc{};
		indexDesc.ByteWidth = sizeof(indices);
		indexDesc.Usage = D3D11_USAGE_IMMUTABLE;
		indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
		D3D11_SUBRESOURCE_DATA indexData{ indices.data(), 0, 0 };
		DX::ThrowIfFailed(device->CreateBuffer(&indexDesc, &indexData, splatIndices.put()));
		render::annotation::SetName(splatIndices.get(), "PhysicalLens::BeamTriangles");
		D3D11_BUFFER_DESC args{};
		args.ByteWidth = 128;
		args.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		args.MiscFlags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
		DX::ThrowIfFailed(device->CreateBuffer(&args, nullptr, indirect.put()));
		render::annotation::SetName(indirect.get(), "PhysicalLens::IndirectArguments");
		D3D11_UNORDERED_ACCESS_VIEW_DESC argView{};
		argView.Format = DXGI_FORMAT_R32_TYPELESS;
		argView.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
		argView.Buffer.NumElements = 32;
		argView.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
		DX::ThrowIfFailed(device->CreateUnorderedAccessView(indirect.get(), &argView, indirectUAV.put()));
		render::annotation::SetName(indirectUAV.get(), "PhysicalLens::IndirectArguments UAV");
		D3D11_SHADER_RESOURCE_VIEW_DESC argRead{};
		argRead.Format = DXGI_FORMAT_R32_TYPELESS;
		argRead.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
		argRead.BufferEx.NumElements = 32;
		argRead.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
		DX::ThrowIfFailed(device->CreateShaderResourceView(indirect.get(), &argRead, indirectSRV.put()));
		render::annotation::SetName(indirectSRV.get(), "PhysicalLens::IndirectArguments SRV");
		bundles = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 8>>(SourceCount * PhysicalLensOptics::PathsPerSource * 3, true, false), SourceCount * PhysicalLensOptics::PathsPerSource * 3);
		bundles->SetName("PhysicalLens::Bundles");
		bundles->CreateSRV();
		bundles->CreateUAV();
		cachedPreset = -1;
		rays = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 4>>(rayCount, true, false), rayCount);
		rays->SetName("PhysicalLens::Rays");
		rays->CreateSRV();
		rays->CreateUAV();
		constexpr unsigned pupilCount = SourceCount * PhysicalLensOptics::PathsPerSource * PhysicalLensOptics::Grid;
		pupils = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 2>>(pupilCount, true, false), pupilCount);
		pupils->SetName("PhysicalLens::PupilCoordinates");
		pupils->CreateSRV();
		pupils->CreateUAV();
		constexpr unsigned planCount = 65 * PhysicalLensOptics::MaxPaths;
		planTable = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<std::array<float, 4>>(planCount * 6, true, false), planCount * 6);
		planTable->SetName("PhysicalLens::PlanningTable");
		planTable->CreateSRV();
		planTable->CreateUAV();
		planStatus = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<unsigned>(planCount, true, false), planCount);
		planStatus->SetName("PhysicalLens::PlanningValidity");
		planStatus->CreateUAV();
		constexpr unsigned requests = 4 * PhysicalLensOptics::PathsPerSource;
		planRequests = std::make_unique<StructuredBuffer>(buffer::StructuredBufferDesc<unsigned>(requests, true, false), requests);
		planRequests->SetName("PhysicalLens::PlanningRequests");
		planRequests->CreateSRV();
		planRequests->CreateUAV();
		args.ByteWidth = 16;
		argView.Buffer.NumElements = 4;
		DX::ThrowIfFailed(device->CreateBuffer(&args, nullptr, planArguments.put()));
		render::annotation::SetName(planArguments.get(), "PhysicalLens::PlanningDispatch");
		DX::ThrowIfFailed(device->CreateUnorderedAccessView(planArguments.get(), &argView, planArgumentsUAV.put()));
		render::annotation::SetName(planArgumentsUAV.get(), "PhysicalLens::PlanningDispatch UAV");
		D3D11_TEXTURE2D_DESC desc{};
		desc = inputDesc;
		desc.Width = std::max(1u, (desc.Width + 1) / 2);
		desc.Height = std::max(1u, (desc.Height + 1) / 2);
		desc.MipLevels = 1;
		desc.ArraySize = 3;
		// Floating-point blending must not overflow on concentrated caustics.
		desc.Format = DXGI_FORMAT_R32_FLOAT;
		desc.SampleDesc = { 1, 0 };
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
		desc.CPUAccessFlags = desc.MiscFlags = 0;
		output = std::make_unique<Texture2D>(desc);
		render::annotation::SetName(output->resource.get(), "PhysicalLens::Ghosts");
		D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
		srv.Format = desc.Format;
		srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
		srv.Texture2DArray.MipLevels = 1;
		srv.Texture2DArray.ArraySize = 3;
		output->CreateSRV(srv);

		D3D11_UNORDERED_ACCESS_VIEW_DESC resolved{};
		resolved.Format = desc.Format;
		resolved.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
		resolved.Texture2DArray.ArraySize = 3;
		output->CreateUAV(resolved);
		D3D11_RENDER_TARGET_VIEW_DESC rtv{};
		rtv.Format = desc.Format;
		rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
		rtv.Texture2DArray.ArraySize = 1;
		for (unsigned channel = 0; channel < 3; ++channel) {
			if (channel < 2) {
				rtv.Texture2DArray.FirstArraySlice = channel;
				channelTargets[channel] = nullptr;
				DX::ThrowIfFailed(device->CreateRenderTargetView(output->resource.get(), &rtv, channelTargets[channel].put()));
				render::annotation::SetName(channelTargets[channel].get(), "PhysicalLens::SpectralTarget");
			}
			channelParameters[channel] = std::make_unique<ConstantBuffer>(buffer::ConstantBufferDesc<std::array<unsigned, 4>>());
			channelParameters[channel]->SetName("PhysicalLens::SpectralBand");
			channelParameters[channel]->Update(std::array<unsigned, 4>{ channel, 0, 0, 0 });
		}
		// Keep both short-wave responses in one ROP target. Resolve adds violet
		// to red once, avoiding MRT blending without tracing another wavelength.
		desc.ArraySize = desc.MipLevels = 1;
		desc.Format = DXGI_FORMAT_R32G32_FLOAT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
		blueViolet = std::make_unique<Texture2D>(desc);
		render::annotation::SetName(blueViolet->resource.get(), "PhysicalLens::BlueViolet");
		D3D11_SHADER_RESOURCE_VIEW_DESC packedSRV{};
		packedSRV.Format = desc.Format;
		packedSRV.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		packedSRV.Texture2D.MipLevels = 1;
		blueViolet->CreateSRV(packedSRV);
		D3D11_RENDER_TARGET_VIEW_DESC packedRTV{};
		packedRTV.Format = desc.Format;
		packedRTV.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		blueViolet->CreateRTV(packedRTV);
		// Width is driven by the emitter footprint; large sources no longer
		// expand every beam over the half-resolution target. Four guard texels
		// keep reconstruction continuous at the screen boundary.
		const unsigned fineWidth = desc.Width, fineHeight = desc.Height;
		desc.Format = packedSRV.Format = packedRTV.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		for (unsigned level = 0; level < areaLayers.size(); ++level) {
			desc.Width = std::max(1u, fineWidth >> (2 + 2 * level)) + 8;
			desc.Height = std::max(1u, fineHeight >> (2 + 2 * level)) + 8;
			areaLayers[level] = std::make_unique<Texture2D>(desc);
			render::annotation::SetName(areaLayers[level]->resource.get(), ("PhysicalLens::AreaLayer" + std::to_string(level)).c_str());
			areaLayers[level]->CreateSRV(packedSRV);
			areaLayers[level]->CreateRTV(packedRTV);
			for (unsigned band = 0; band < 3; ++band) {
				auto& constants = areaParameters[level * 3 + band];
				constants = std::make_unique<ConstantBuffer>(buffer::ConstantBufferDesc<std::array<unsigned, 4>>());
				constants->SetName("PhysicalLens::AreaBand");
				constants->Update(std::array<unsigned, 4>{ band, level + 1, 0, 0 });
			}
		}
		D3D11_BLEND_DESC blend{};
		auto& target = blend.RenderTarget[0];
		target.BlendEnable = TRUE;
		target.SrcBlend = target.DestBlend = target.SrcBlendAlpha = target.DestBlendAlpha = D3D11_BLEND_ONE;
		target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		DX::ThrowIfFailed(device->CreateBlendState(&blend, additive.put()));
		render::annotation::SetName(additive.get(), "PhysicalLens::Additive");
		D3D11_RASTERIZER_DESC raster{};
		raster.FillMode = D3D11_FILL_SOLID;
		raster.CullMode = D3D11_CULL_NONE;
		raster.DepthClipEnable = TRUE;
		DX::ThrowIfFailed(device->CreateRasterizerState(&raster, twoSided.put()));
		render::annotation::SetName(twoSided.get(), "PhysicalLens::TwoSided");
		D3D11_SAMPLER_DESC sample{};
		sample.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
		sample.MaxLOD = D3D11_FLOAT32_MAX;
		DX::ThrowIfFailed(device->CreateSamplerState(&sample, sampler.put()));
		render::annotation::SetName(sampler.get(), "PhysicalLens::Sampler");
	}

	PhysicalLensImaging::GPUParameters LensImaging::Pipeline::OpticalParameters(const Settings& settings) const
	{
		auto data = PhysicalLensImaging::UploadParameters(PhysicalLensImaging::Reverse(cachedImagingModel), 0,
			optical.blades, DirectX::XMConvertToRadians(optical.rotation), settings.Coating);
		data.bladeCurvature = BladeCurvature();
		return data;
	}

	void LensImaging::Pipeline::UpdateCameraMapping(float aspect, const Settings& settings)
	{
		if (!settings.ImageEffects)
			return;
		const auto& shader = cameraCS;
		const auto data = OpticalParameters(settings);
		const auto table = PhysicalLensImaging::CameraTable(cachedImagingModel, projectionFocal, aspect, optical.focusM > 0 ? optical.focusM * 1000.0 : PhysicalLensImaging::Infinity);
		if (!cameraValid || std::memcmp(&data, &cachedCameraParameters, sizeof(data)) || std::memcmp(&table, &cachedCameraTable, sizeof(table))) {
			cameraParameters->Update(data);
			cameraTableParameters->Update(table);
			auto* ctx = commands.get();
			recordedWork = true;
			{
				ctx->OMSetRenderTargets(0, nullptr, nullptr);
				ID3D11Buffer* buffers[]{ cameraParameters->CB(), cameraTableParameters->CB() };
				ctx->CSSetConstantBuffers(0, 2, buffers);
				ID3D11UnorderedAccessView* outputs[5]{ nullptr, cameraMap->uav.get(), nullptr, nullptr, nullptr };
				ctx->CSSetUnorderedAccessViews(0, 5, outputs, nullptr);
				ctx->CSSetShader(shader.get(), nullptr, 0);
				ctx->Dispatch(table.width, table.height, 3);
			}

			cachedCameraParameters = data;
			cachedCameraTable = table;
			cameraValid = true;
		}
		cameraReady = cameraValid;
	}

	bool LensImaging::Pipeline::UpdateDiffraction(unsigned width, unsigned height, const Settings& settings)
	{
		if (!settings.Diffraction || (settings.ImageEffects && !cameraReady))
			return false;
		const auto& shaders = waveShaders;
		// Allocate the full-resolution tail only when diffraction is actually used.
		if (!waveRadiance) {
			D3D11_TEXTURE2D_DESC tailDesc{};
			tailDesc.Width = width;
			tailDesc.Height = height;
			tailDesc.MipLevels = tailDesc.SampleDesc.Count = 1;
			tailDesc.ArraySize = 3;
			tailDesc.Format = DXGI_FORMAT_R32_FLOAT;
			tailDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
			waveRadiance = std::make_unique<Texture2D>(tailDesc);
			D3D11_SHADER_RESOURCE_VIEW_DESC tailSRV{};
			tailSRV.Format = tailDesc.Format;
			tailSRV.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
			tailSRV.Texture2DArray.MipLevels = 1;
			tailSRV.Texture2DArray.ArraySize = 3;
			waveRadiance->CreateSRV(tailSRV);
			D3D11_UNORDERED_ACCESS_VIEW_DESC tailUAV{};
			tailUAV.Format = tailDesc.Format;
			tailUAV.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
			tailUAV.Texture2DArray.ArraySize = 3;
			waveRadiance->CreateUAV(tailUAV);
		}
		const auto optics = OpticalParameters(settings);
		const auto table = PhysicalLensImaging::CameraTable(cachedImagingModel, projectionFocal, float(width) / height, optical.focusM > 0 ? optical.focusM * 1000.0 : PhysicalLensImaging::Infinity);
		// Resolve fine dirt on a 512-sample pupil within the existing 1024 FFT.
		// DiffractionTable adjusts the Fourier step, preserving the optical scale.
		auto sampling = PhysicalLensImaging::DiffractionTable(table, width, height, optical.fNumber, settings.StarburstSize, settings.StarburstIntensity, 512u);
		// The camera aperture is equal-area; FFT coordinates span its outer radius.
		if (optical.linked)
			for (auto& band : sampling.sampling)
				for (auto& value : band) value /= cameraApertureExtent;
		sampling.enabled = settings.ImageEffects ? 2.f : 1.f;
		sampling.surface = { settings.SurfaceScatter, float(settings.LensPreset + 1), float((optical.linked ? optical.focalMM : cachedImagingModel.focalLength) / (2 * optical.fNumber) * cameraApertureExtent), settings.DirtOpacity };
		sampling.pupilDirt = { settings.DirtDensity, settings.DirtSize, settings.LensScratchLength, DirectX::XMConvertToRadians(settings.ScratchSpread) };
		auto cacheSampling = sampling;
		// Source gain and unused legacy surface fields do not change the real-pupil FFT.
		cacheSampling.starburst[1] = cachedWaveParameters.starburst[1];
		cacheSampling.surface[0] = cachedWaveParameters.surface[0];
		cacheSampling.surface[2] = cachedWaveParameters.surface[2];
		cacheSampling.enabled = cachedWaveParameters.enabled;
		if (!waveValid || optics.blades != cachedWaveOptics.blades || optics.rotation != cachedWaveOptics.rotation || optics.bladeCurvature != cachedWaveOptics.bladeCurvature || std::memcmp(&cacheSampling, &cachedWaveParameters, sizeof(cacheSampling))) {
			cameraParameters->Update(optics);
			cameraTableParameters->Update(table);
			waveParameters->Update(sampling);
			auto* ctx = commands.get();
			recordedWork = true;
			{
				ctx->OMSetRenderTargets(0, nullptr, nullptr);
				ID3D11UnorderedAccessView* empty[6]{};
				ctx->CSSetUnorderedAccessViews(0, 6, empty, nullptr);
				ID3D11Buffer* buffers[]{ cameraParameters->CB(), cameraTableParameters->CB(), waveParameters->CB() };
				ctx->CSSetConstantBuffers(0, 3, buffers);
				const auto dispatch = [&](unsigned shader, ID3D11ShaderResourceView* source, ID3D11UnorderedAccessView* target, unsigned slot, unsigned x, unsigned y, unsigned z) {
					ctx->CSSetShaderResources(1, 1, &source);
					ctx->CSSetUnorderedAccessViews(slot, 1, &target, nullptr);
					ctx->CSSetShader(shaders[shader].get(), nullptr, 0);
					ctx->Dispatch(x, y, z);
					source = nullptr;
					target = nullptr;
					ctx->CSSetShaderResources(1, 1, &source);
					ctx->CSSetUnorderedAccessViews(slot, 1, &target, nullptr);
				};
				// The paper path reuses one real-pupil spectrum for all wavelengths.
				// Higher-density pupils are cache-only. The final atlas and
				// all per-frame source/tile/composite resources remain 512 squared.
				dispatch(0, nullptr, waveTextures[0]->uav.get(), 2, 128, 128, 1);
				dispatch(1, waveTextures[0]->srv.get(), waveTextures[2]->uav.get(), 3, 1024, 1, 1);
				dispatch(1, waveTextures[2]->srv.get(), waveTextures[0]->uav.get(), 3, 1024, 1, 1);
				dispatch(2, waveTextures[0]->srv.get(), waveTextures[2]->uav.get(), 3, 128, 128, 1);
				dispatch(8, waveTextures[2]->srv.get(), waveTextures[0]->uav.get(), 3, 1024, 1, 1);
				dispatch(8, waveTextures[0]->srv.get(), waveTextures[2]->uav.get(), 3, 1024, 1, 1);
				dispatch(4, waveTextures[2]->srv.get(), waveTextures[0]->uav.get(), 4, 64, 64, 3);
				dispatch(3, waveTextures[0]->srv.get(), waveTextures[2]->uav.get(), 3, 512, 3, 1);
				dispatch(3, waveTextures[2]->srv.get(), waveTextures[1]->uav.get(), 3, 512, 3, 1);
				dispatch(5, waveTextures[1]->srv.get(), waveKernel->UAV(), 5, 3, 1, 1);
				dispatch(6, waveTextures[1]->srv.get(), waveMaxMipUAVs[0].get(), 3, 64, 64, 3);
				for (unsigned mip = 1; mip < 7; ++mip) dispatch(7, waveMaxMipSRVs[mip - 1].get(), waveMaxMipUAVs[mip].get(), 3, std::max(1u, (64u >> mip) / 8), std::max(1u, (64u >> mip) / 8), 3);
			}

			cachedWaveOptics = optics;

			cachedWaveParameters = sampling;
			waveValid = true;
		} else if (std::memcmp(&sampling, &cachedWaveParameters, sizeof(sampling))) {
			waveParameters->Update(sampling);
			cachedWaveParameters = sampling;
		}
		return true;
	}

	bool LensImaging::Pipeline::UpdateGhostWave(const Settings& settings)
	{
		const auto& shaders = ghostWaveShaders;
		PhysicalLensGhostWave::Parameters data;
		data.aperture = { float(optical.blades), BladeCurvature(),
			DirectX::XMConvertToRadians(optical.rotation), optical.fNumber };
		data.surface = { settings.SurfaceScatter, float((optical.linked ? optical.focalMM : cachedImagingModel.focalLength) / (2 * optical.fNumber) * cameraApertureExtent), float(settings.LensPreset + 1), 0 };
		if (ghostWaveValid && data.aperture == cachedGhostWave.aperture && data.surface == cachedGhostWave.surface)
			return true;
		auto* ctx = commands.get();
		recordedWork = true;
		{
			ctx->OMSetRenderTargets(0, nullptr, nullptr);
			ID3D11ShaderResourceView* empty[6]{};
			ctx->PSSetShaderResources(0, 6, empty);
			ctx->VSSetShaderResources(0, 6, empty);
			// Texture 1 is the live direct-source PSF. Only 0/2 are scratch.
			PhysicalLensGhostWave::Bake(ctx, { shaders[0].get(), shaders[1].get(), shaders[2].get(), shaders[3].get() },
				ghostWaveParameters->CB(), data, { waveTextures[0]->srv.get(), waveTextures[2]->srv.get() },
				{ waveTextures[0]->uav.get(), waveTextures[2]->uav.get() }, ghostMaterial->srv.get(), ghostMaterial->uav.get(),
				ghostDiffraction->srv.get(), ghostDiffraction->uav.get());
		}

		cachedGhostWave = data;
		ghostWaveValid = true;
		return true;
	}

	void LensImaging::Pipeline::Render(const Settings& settings, const LensSettings& lensSettings, ID3D11ShaderResourceView* scene,
		ID3D11ShaderResourceView* adaptation, ID3D11Buffer* meter, float dt)
	{
		recordedWork = outputReady = cameraReady = waveReady = false;
		const auto frame = render::GetFrameState();
		const auto s = NormaliseLens(lensSettings);
		const float aspect = float(inputDesc.Width) / inputDesc.Height;
		optical = { s.FNumber, s.FocusDistanceM, s.ApertureRotation, s.roundness, s.focalLengthMM,
			s.focalLengthMM > 0 ? unsigned(s.ApertureBlades) : PhysicalLensOptics::ApertureBladeCount(s.LensPreset, s.ApertureBlades), s.focalLengthMM > 0 };
		if (!configurationValid || cachedPreset != s.LensPreset || cachedFNumber != optical.fNumber || cachedFocusDistance != optical.focusM || cachedZoom != s.ZoomPosition || cachedCoating != settings.Coating || cachedFocalMM != optical.focalMM || cachedLinked != optical.linked ||
			(optical.linked && (cachedCameraBladeCount != optical.blades || cachedCameraRoundness != optical.roundness))) {
			const double focusMM = optical.focusM > 0 ? optical.focusM * 1000.0 : PhysicalLensImaging::Infinity;
			PhysicalLensImaging::Model imagingModel;
			double nextProjectionFocal = 0;
			float apertureExtent = cameraApertureExtent;
			bool configured;
			if (optical.linked) {
				auto cameraInfinity = cachedCameraInfinity;
				if (!cachedLinked || cachedPreset != s.LensPreset || cachedFocalMM != optical.focalMM || cachedFNumber != optical.fNumber) {
					if (!PhysicalLensImaging::CameraInfinity(s.LensPreset, optical.focalMM, optical.fNumber, cameraInfinity)) {
						configurationValid = false;
						return;
					}
				}
				if (!cachedLinked || cachedCameraBladeCount != optical.blades || cachedCameraRoundness != optical.roundness)
					apertureExtent = float(PhysicalLensImaging::CameraApertureExtent(optical.blades, optical.roundness));
				configured = PhysicalLensImaging::FocusCamera(cameraInfinity, optical.fNumber, focusMM,
					apertureExtent, imagingModel, nextProjectionFocal);
				if (configured)
					cachedCameraInfinity = std::move(cameraInfinity);
			} else {
				apertureExtent = 1;
				configured = PhysicalLensImaging::Configure(s.LensPreset, optical.fNumber, s.ZoomPosition, focusMM, imagingModel, nextProjectionFocal);
			}
			configurationValid = configured;
			if (!configured)
				return;
			cachedImagingModel = std::move(imagingModel);
			projectionFocal = nextProjectionFocal;
			cameraApertureExtent = apertureExtent;
			lastGhostFrame = ~0u;
			if (paths) {
				cachedLens = PhysicalLensImaging::GhostModel(cachedImagingModel, projectionFocal);
				std::vector<PhysicalLensOptics::GhostPath> allPaths(PhysicalLensOptics::MaxPaths);
				cachedPathCount = 0;
				for (unsigned back = 1; back < cachedLens.count; ++back)
					for (unsigned front = 0; front < back; ++front)
						if (!cachedLens.interfaces[back].stop && !cachedLens.interfaces[front].stop)
							allPaths[cachedPathCount++] = PhysicalLensOptics::BuildPath(cachedLens, back, front, settings.Coating);
				paths->Update(allPaths.data(), allPaths.size() * sizeof(allPaths[0]));
			}
			cachedPreset = s.LensPreset;
			cachedFNumber = optical.fNumber;
			cachedFocusDistance = optical.focusM;
			cachedZoom = s.ZoomPosition;
			cachedCoating = settings.Coating;
			cachedFocalMM = optical.focalMM;
			cachedLinked = optical.linked;
			cachedCameraBladeCount = optical.blades;
			cachedCameraRoundness = optical.roundness;
			planningValid = false;
		}
		if (optical.linked) {
			// Limit the ray table to the scaled image circle without cropping FO4's projection.
			const auto widest = s.LensPreset == PhysicalLensOptics::PresetCount ?
			                        PhysicalLensImaging::CanonZoomAtNode(0, s.FNumber) :
			                        PhysicalLensImaging::Prime(s.LensPreset, s.FNumber);
			const double scale = s.focalLengthMM / widest.focalLength;
			cachedImagingModel.gateWidth = std::min<double>(s.sensorWidthMM, scale * widest.gateWidth);
			cachedImagingModel.gateHeight = std::min<double>(s.sensorWidthMM / aspect, scale * widest.gateHeight);
		}
		const auto& lens = cachedLens;
		Parameters data{};
		UpdateCameraMapping(aspect, settings);
		const bool renderWave = UpdateDiffraction(inputDesc.Width, inputDesc.Height, settings);
		if (settings.LensIntensity == 0 && !renderWave)
			return;
		data.width = inputDesc.Width;
		data.height = inputDesc.Height;
		data.surfaceCount = lens.count;
		data.surfaces = lens.interfaces;
		data.pathCount = cachedPathCount;
		const auto& prescription = cachedImagingModel;
		// Central crop of the lens's actual format. Screen UV maps onto this virtual
		// cinema/still camera; game FOV no longer invents a different sensor each frame.
		data.sensorWidth = float(std::min(prescription.gateWidth, prescription.gateHeight * data.width / data.height));
		data.sensorHeight = data.sensorWidth * data.height / data.width;
		data.sensorZ = lens.sensorZ;
		data.focalLength = lens.focalLength;
		// The input is an already formed image. Normalize ghost flux to the direct
		// pupil at the selected f-number, not to a permanently wide-open lens.
		data.pupilRadius = lens.pupilRadius;
		data.intensity = settings.LensIntensity * cameraApertureExtent * cameraApertureExtent;
		data.ghostDiffraction = settings.GhostDiffraction;
		data.fNumber = optical.fNumber;
		data.reserved = 1;
		data.beamState = lastGhostFrame != ~0u && frame.engineFrame == lastGhostFrame + 1 && !frame.HasReset() ? 2.f : 1.f;
		data.cutoffRelease = std::exp(-2.44932f * std::clamp(dt, 0.f, .25f));
		data.alignmentVariation = settings.AlignmentVariation;
		data.lensSeed = float(settings.LensPreset + 1);
		if (settings.LensIntensity > 0 && settings.GhostDiffraction > 0 && !UpdateGhostWave(settings))
			return;
		data.maxSources = settings.MaxSources;
		data.threshold = .18f * std::exp2(settings.LensThresholdEV);
		data.coating = settings.Coating;
		data.blades = optical.blades;
		// Fixed blade curvature in millimetres: relative rounding falls as the iris
		// closes. Mechanical blade geometry is an estimate, not patent lens data.
		data.bladeCurvature = BladeCurvature();
		data.rotation = DirectX::XMConvertToRadians(optical.rotation);
		data.outputWidth = (float)output->desc.Width;
		data.outputHeight = (float)output->desc.Height;
		// FO4's resolved cinematic scene is linear and has no pre-exposure multiplier.
		data.exposureDecode = 1.f;
		data.autoExposure = adaptation ? 1.f : 0.f;
		data.manualExposure = settings.UsesLocalExposure() ? settings.Exposure : 1.f;
		parameters->Update(data);
		auto* ctx = commands.get();
		recordedWork = true;
		{
			ctx->OMSetRenderTargets(0, nullptr, nullptr);
			ID3D11Buffer* cb = parameters->CB();
			ctx->CSSetConstantBuffers(0, 1, &cb);
			ID3D11Buffer* exposureCB = adaptation ? meter : nullptr;
			ctx->CSSetConstantBuffers(1, 1, &exposureCB);
			ID3D11ShaderResourceView* srvs[6]{ scene, nullptr, nullptr, nullptr };
			srvs[5] = adaptation;
			ID3D11UnorderedAccessView* uavs[5]{ candidates->UAV(), nullptr, nullptr, nullptr, regions->UAV() };
			ctx->CSSetShaderResources(0, 6, srvs);
			ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
			ctx->CSSetShader(extractCS.get(), nullptr, 0);
			ctx->Dispatch(64, 36, 1);
			ctx->CSSetShader(prepareCS.get(), nullptr, 0);
			ctx->Dispatch(1, 1, 1);
			ctx->CSSetShader(splitCS.get(), nullptr, 0);
			ctx->Dispatch(64, 36, 1);
			// Rank connected components from both energy layers under one budget.
			uavs[1] = sources->UAV();
			ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
			ctx->CSSetShader(selectCS.get(), nullptr, 0);
			ctx->Dispatch(1, 1, 1);
			uavs[1] = nullptr;
			uavs[0] = nullptr;
			uavs[4] = nullptr;
			ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
			srvs[0] = nullptr;
			srvs[1] = sources->SRV();
			ctx->CSSetShaderResources(0, 6, srvs);

			if (renderWave) {
				ID3D11Buffer* waveCB = waveParameters->CB();
				ctx->CSSetConstantBuffers(2, 1, &waveCB);
				srvs[0] = settings.ImageEffects ? cameraMap->srv.get() : nullptr;
				srvs[3] = waveKernel->SRV();
				srvs[4] = waveMax->srv.get();
				ctx->CSSetShaderResources(0, 6, srvs);
				uavs[0] = waveSources->UAV();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				ctx->CSSetShader(waveSourcesCS.get(), nullptr, 0);
				ctx->Dispatch(1, 1, 1);
				uavs[0] = nullptr;
				uavs[1] = waveTiles->UAV();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				srvs[0] = nullptr;
				srvs[1] = settings.ImageEffects ? cameraMap->srv.get() : nullptr;
				srvs[2] = waveSources->SRV();
				srvs[3] = regions->SRV();
				ctx->CSSetShaderResources(0, 6, srvs);
				const unsigned dispatch[4]{ 0, 12, 0, 0 };
				ctx->UpdateSubresource(waveDispatch.get(), 0, nullptr, dispatch, 0, 0);
				uavs[2] = waveDispatchUAV.get();
				uavs[3] = waveWorkTiles->UAV();
				ctx->CSSetUnorderedAccessViews(2, 2, uavs + 2, nullptr);
				ctx->CSSetShader(waveTilesCS.get(), nullptr, 0);
				ctx->Dispatch(((data.width + 15) / 16 + 7) / 8, ((data.height + 15) / 16 + 7) / 8, 1);
				uavs[1] = uavs[2] = uavs[3] = nullptr;
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				srvs[0] = waveSources->SRV();
				srvs[1] = waveTiles->SRV();
				srvs[2] = waveTextures[1]->srv.get();
				srvs[3] = waveWorkTiles->SRV();
				srvs[4] = waveDispatchSRV.get();
				ctx->CSSetShaderResources(0, 6, srvs);
				uavs[0] = waveRadiance->uav.get();
				ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
				auto* linear = sampler.get();
				ctx->CSSetSamplers(0, 1, &linear);
				ctx->CSSetShader(waveTailCS.get(), nullptr, 0);
				ctx->DispatchIndirect(waveDispatch.get(), 0);
				uavs[0] = nullptr;
				ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
				srvs[0] = nullptr;
				srvs[1] = sources->SRV();
				srvs[2] = nullptr;
				srvs[3] = nullptr;
				srvs[4] = nullptr;
				ctx->CSSetShaderResources(0, 6, srvs);
				waveReady = true;
			}
			if (settings.LensIntensity > 0) {
				srvs[2] = paths->SRV();
				ctx->CSSetShaderResources(0, 6, srvs);
				const unsigned args[32]{ (PhysicalLensOptics::Vertices + 63) / 64, 0, 3, PhysicalLensOptics::BeamDrawVertices, 0, 0, 0, 0, 1, 0, 1, 0, 1, 0, 3, 0,
					PhysicalLensOptics::BeamDrawVertices, 0, 0, 0, 0, PhysicalLensOptics::BeamDrawVertices, 0, 0, 0, 0, PhysicalLensOptics::BeamDrawVertices, 0, 0, 0, 0, 0 };
				ctx->UpdateSubresource(indirect.get(), 0, nullptr, args, 0, 0);
				uavs[2] = jobs->UAV();
				uavs[3] = indirectUAV.get();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				ctx->CSSetShader(jobsCS.get(), nullptr, 0);
				ctx->Dispatch(data.maxSources, 1, 1);
				uavs[3] = nullptr;
				ctx->CSSetUnorderedAccessViews(3, 1, &uavs[3], nullptr);
				// Cache only selected paths and neighbouring incidence anchors. Cold
				// frames use the same basis as warm frames; there is no late LOD switch.
				if (!planningValid || plannedSensorWidth != data.sensorWidth || plannedSensorHeight != data.sensorHeight) {
					const unsigned zero[4]{};
					ctx->ClearUnorderedAccessViewUint(planStatus->UAV(), zero);
					planningValid = true;
					plannedSensorWidth = data.sensorWidth;
					plannedSensorHeight = data.sensorHeight;
				}
				const unsigned bakeArgs[4]{ 0, 1, 1, 0 };
				ctx->UpdateSubresource(planArguments.get(), 0, nullptr, bakeArgs, 0, 0);
				uavs[2] = nullptr;
				uavs[0] = planStatus->UAV();
				uavs[3] = planArgumentsUAV.get();
				uavs[4] = planRequests->UAV();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				srvs[3] = jobs->SRV();
				ctx->CSSetShaderResources(3, 1, &srvs[3]);
				ctx->CSSetShader(requestPlansCS.get(), nullptr, 0);
				ctx->DispatchIndirect(indirect.get(), 32);
				uavs[0] = uavs[3] = uavs[4] = nullptr;
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				ID3D11ShaderResourceView* planView = nullptr;
				ctx->CSSetShaderResources(6, 1, &planView);
				srvs[0] = planRequests->SRV();
				srvs[3] = nullptr;
				ctx->CSSetShaderResources(0, 6, srvs);
				auto* planDestination = planTable->UAV();
				ctx->CSSetUnorderedAccessViews(5, 1, &planDestination, nullptr);
				ctx->CSSetShader(bakePlansCS.get(), nullptr, 0);
				ctx->DispatchIndirect(planArguments.get(), 0);
				planDestination = nullptr;
				ctx->CSSetUnorderedAccessViews(5, 1, &planDestination, nullptr);
				srvs[0] = nullptr;
				ctx->CSSetShaderResources(0, 1, srvs);
				uavs[2] = jobs->UAV();
				uavs[4] = pupils->UAV();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				planView = planTable->SRV();
				ctx->CSSetShaderResources(6, 1, &planView);
				ctx->CSSetShader(expandCS.get(), nullptr, 0);
				ctx->DispatchIndirect(indirect.get(), 32);
				planView = nullptr;
				ctx->CSSetShaderResources(6, 1, &planView);
				uavs[4] = nullptr;
				uavs[2] = nullptr;
				uavs[3] = nullptr;
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				srvs[3] = jobs->SRV();
				srvs[4] = pupils->SRV();
				ctx->CSSetShaderResources(0, 6, srvs);
				uavs[1] = rays->UAV();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				ctx->CSSetShader(traceCS.get(), nullptr, 0);
				ctx->DispatchIndirect(indirect.get(), 0);
				ctx->CSSetShader(shadeCS.get(), nullptr, 0);
				ctx->DispatchIndirect(indirect.get(), 0);
				lastGhostFrame = frame.engineFrame;
				uavs[1] = nullptr;
				uavs[4] = bundles->UAV();
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				srvs[0] = rays->SRV();
				ctx->CSSetShaderResources(0, 1, srvs);
				ctx->CSSetShader(reduceCS.get(), nullptr, 0);
				ctx->DispatchIndirect(indirect.get(), 48);
				uavs[4] = nullptr;
				uavs[1] = nullptr;
				srvs[1] = nullptr;
				ctx->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
				ctx->CSSetShaderResources(0, 6, srvs);
				const float clear[4]{};
				for (auto& target : channelTargets) ctx->ClearRenderTargetView(target.get(), clear);
				ctx->ClearRenderTargetView(blueViolet->rtv.get(), clear);
				ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
				ctx->VSSetShader(ghostVS.get(), nullptr, 0);
				ctx->PSSetShader(ghostPS.get(), nullptr, 0);
				const auto setTarget = [&](ID3D11RenderTargetView* view, float w, float h) {
					const D3D11_VIEWPORT viewport{ 0, 0, w, h, 0, 1 };
					ctx->RSSetViewports(1, &viewport);
					ctx->OMSetRenderTargets(1, &view, nullptr);
				};
				ctx->OMSetBlendState(additive.get(), clear, ~0u);
				ctx->RSSetState(twoSided.get());
				ctx->VSSetConstantBuffers(0, 1, &cb);
				ctx->PSSetConstantBuffers(0, 1, &cb);
				auto* edgeView = ghostDiffraction->srv.get();
				auto* edgeSampler = sampler.get();
				ctx->PSSetShaderResources(5, 1, &edgeView);
				ctx->PSSetSamplers(0, 1, &edgeSampler);
				ctx->VSSetSamplers(0, 1, &edgeSampler);
				srvs[4] = bundles->SRV();
				srvs[0] = rays->SRV();
				srvs[1] = sources->SRV();
				srvs[5] = edgeView;
				ctx->VSSetShaderResources(0, 6, srvs);
				ctx->IASetIndexBuffer(splatIndices.get(), DXGI_FORMAT_R16_UINT, 0);
				for (unsigned channel = 0; channel < 3; ++channel) {
					if (channel == 2) {
						ctx->PSSetShader(ghostVioletPS.get(), nullptr, 0);
						setTarget(blueViolet->rtv.get(), data.outputWidth, data.outputHeight);
					} else
						setTarget(channelTargets[channel].get(), data.outputWidth, data.outputHeight);
					ID3D11Buffer* band = channelParameters[channel]->CB();
					ctx->VSSetConstantBuffers(1, 1, &band);
					ctx->PSSetConstantBuffers(1, 1, &band);
					ctx->DrawIndexedInstancedIndirect(indirect.get(), 12);
				}
				ctx->PSSetShader(ghostAreaPS.get(), nullptr, 0);
				for (unsigned level = 0; level < areaLayers.size(); ++level) {
					auto& target = areaLayers[level];
					ctx->ClearRenderTargetView(target->rtv.get(), clear);
					float width = float(std::max(1u, unsigned(data.outputWidth) >> (2 + 2 * level)) + 8);
					float height = float(std::max(1u, unsigned(data.outputHeight) >> (2 + 2 * level)) + 8);
					setTarget(target->rtv.get(), width, height);
					for (unsigned channel = 0; channel < 3; ++channel) {
						ID3D11Buffer* band = areaParameters[level * 3 + channel]->CB();
						ctx->VSSetConstantBuffers(1, 1, &band);
						ctx->PSSetConstantBuffers(1, 1, &band);
						ctx->DrawIndexedInstancedIndirect(indirect.get(), 64 + 20 * level);
					}
				}
				ctx->OMSetRenderTargets(0, nullptr, nullptr);
				srvs[0] = indirectSRV.get();
				srvs[1] = blueViolet->srv.get();
				for (unsigned level = 0; level < areaLayers.size(); ++level) srvs[2 + level] = areaLayers[level]->srv.get();
				uavs[0] = output->uav.get();
				uavs[1] = waveTiles->UAV();
				ctx->CSSetShaderResources(0, 5, srvs);
				ctx->CSSetSamplers(0, 1, &edgeSampler);
				ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
				ctx->CSSetShader(resolveCS.get(), nullptr, 0);
				ctx->Dispatch((unsigned(data.outputWidth) + 7) / 8, (unsigned(data.outputHeight) + 7) / 8, 1);
			}
		}

		outputReady = settings.LensIntensity > 0;
	}

	LensImaging::LensImaging(ID3D11Device* device, UINT width, UINT height, bool highlights) :
		_pipeline(std::make_unique<Pipeline>(device, width, height, highlights))
	{}

	LensImaging::~LensImaging() = default;

	void LensImaging::Draw(ID3D11DeviceContext* context, const LensSettings& optics, const Settings& settings,
		ID3D11ShaderResourceView* scene, const LensExposure& exposure, float dt)
	{
		// Isolate the spectral draws, including the indirect arguments, from the cinematic draw.
		if (HasHighlights())
			exposure.BindGame(context, _pipeline->commands.get());
		_pipeline->Render(settings, optics, scene, exposure.adaptation, exposure.meter, dt);
		winrt::com_ptr<ID3D11CommandList> list;
		DX::ThrowIfFailed(_pipeline->commands->FinishCommandList(FALSE, list.put()));
		// Only execution on the immediate context produces measurable GPU work.
		const render::annotation::ScopedEvent event(kPassName, _pipeline->recordedWork);
		context->ExecuteCommandList(list.get(), TRUE);
	}

	bool LensImaging::HasHighlights() const noexcept
	{
		return _pipeline->paths != nullptr;
	}

	ID3D11ShaderResourceView* LensImaging::Map() const
	{
		return _pipeline->cameraReady ? _pipeline->cameraMap->srv.get() : nullptr;
	}

	void LensImaging::Clear(ID3D11DeviceContext* context)
	{
		ID3D11ShaderResourceView* empty[4]{};
		ID3D11Buffer* cb = nullptr;
		engine::BindInjectionShaderResources(context, render::kGhostSlot, 2, empty);
		engine::BindInjectionShaderResources(context, render::kDiffractionSlot, 4, empty);
		engine::BindInjectionConstantBuffers(context, render::kDiffractionConstantsSlot, 1, &cb);
	}

	void LensImaging::Bind(ID3D11DeviceContext* context) const
	{
		const auto& p = *_pipeline;
		ID3D11ShaderResourceView* ghosts[]{ p.outputReady ? p.output->srv.get() : nullptr,
			p.outputReady || p.waveReady ? p.waveTiles->SRV() : nullptr };
		ID3D11ShaderResourceView* waves[]{ p.waveReady ? p.waveKernel->SRV() : nullptr,
			p.waveReady ? p.regions->SRV() : nullptr, p.waveReady ? p.waveSources->SRV() : nullptr,
			p.waveReady ? p.waveRadiance->srv.get() : nullptr };
		auto* cb = p.waveReady ? p.waveParameters->CB() : nullptr;
		engine::BindInjectionShaderResources(context, render::kGhostSlot, 2, ghosts);
		engine::BindInjectionShaderResources(context, render::kDiffractionSlot, 4, waves);
		engine::BindInjectionConstantBuffers(context, render::kDiffractionConstantsSlot, 1, &cb);
	}
}
