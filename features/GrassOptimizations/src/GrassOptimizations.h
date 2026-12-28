#pragma once

#include "FarGrass.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "GrassCuller.h"
#include "GrassOptimizationsSettings.h"
#include "GrassWorker.h"
#include "ObjectMap.h"
#include "ShaderDefines.h"
#include "TerrainMap.h"

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace cs::features
{
	class GrassOptimizations : public ShaderFeature<grass_optimizations_shader::kShaderDefines>
	{
	public:
		using Settings = grass_optimizations::Settings;

		static GrassOptimizations* GetSingleton();

		std::string_view GetName() const override { return "GrassOptimizations"; }
		std::string_view GetDisplayName() const override { return "Better Grass"; }
		std::string GetCategory() const override { return FeatureCategories::kLandscapeAndTextures; }
		std::string GetFeatureSummary() const override
		{
			return "Culls grass on the GPU, clump by clump, and draws each grass type in one call, which costs less. Grass no longer grows inside rocks, roads and floors, and it reaches far past the loaded cells.";
		}

		void Load() override;
		void OnDataLoaded() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void OnRuntimeQuarantined(std::string_view a_phase, std::string_view a_reason) noexcept override;
		void DrawSettings() override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;
		void OnDebugViewSelected(std::uint32_t a_previous) noexcept override;
		bool HasDebugUI() const override { return true; }
		void DrawDebug() override;
		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;

		// How to draw this group; the frame's first call culls all grass.
		[[nodiscard]] grass_optimizations::GroupDraw SelectDraw(const RE::BSGraphics::VertexBuffer* a_stream) noexcept;
		void DrawShape(const RE::BSGraphics::VertexBuffer* a_stream) const { _culler.Draw(a_stream); }

		// Closes the worker's plugin files, and with them all far grass.
		void StopPlacement() noexcept;
		void StartPlacement() { _worker.Start(); }
		[[nodiscard]] bool IsPlacing() const noexcept { return _worker.IsRunning(); }
		// Before the engine drops every grass shape.
		void ReleaseFarGrass(RE::BGSGrassManager& a_manager) noexcept { _farGrass.Release(a_manager, _worker); }
		void ResetFarGrass() noexcept { _farGrass.RequestReset(); }

	private:
		GrassOptimizations() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Takes over the engine's group cull while enabled, else returns it.
		void SyncCulling();
		void ReturnCulling() noexcept;
		// Makes the engine and the worker place the same grass.
		void InstallPlacementHooks();
		void OnFrameBoundary();
		// Null while the settings, the engine or a missing hook keep it off.
		[[nodiscard]] RE::BGSGrassManager* GetFarGrassManager() const noexcept;
		void SyncFarGrass();
		// Keeps the object map current while it clips, else lets go of it.
		void SyncObjectMap();

		settings::LiveSettings<grass_optimizations::kSchema> _live;
		const Settings& _settings = _live.Get();

		grass_optimizations::GrassCuller _culler;
		grass_optimizations::ObjectMap _objectMap;
		grass_optimizations::TerrainMap _terrainMap;
		grass_optimizations::GrassWorker _worker;
		grass_optimizations::FarGrass _farGrass;
		bool _placementHooked = false;
		std::atomic_bool _resourcesReady{ false };
		// The engine's group cull is off and every group is marked visible.
		std::atomic_bool _ownsCulling{ false };

		// Render thread only.
		std::uint32_t _culledFrame = UINT32_MAX;
		bool _culled = false;
		engine::WorldCameraRecord _camera;

		std::atomic<std::uint64_t> _culledFrames{ 0 };
		std::atomic<std::uint64_t> _uncullableFrames{ 0 };
		std::atomic<std::uint64_t> _foreignViewDraws{ 0 };
	};
}
