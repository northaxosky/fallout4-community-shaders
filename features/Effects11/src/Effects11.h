#pragma once

#include "DropScene.h"
#include "Effects11Settings.h"
#include "Feature.h"
#include "FeatureCategories.h"
#include "Rays.h"
#include "SceneHandoff.h"
#include "Settings/LiveSettings.h"
#include "ShaderDefines.h"

#include <atomic>
#include <d3d11_1.h>
#include <optional>
#include <string>

// FO4: an F4CS feature is a registered singleton, and the owner of a cinematic tonemap must be a ShaderInjectionFeature.
struct Effects11 final : cs::ShaderInjectionFeature
{
public:
	static Effects11* GetSingleton();

	std::string_view GetName() const override { return "Effects11"; }
	std::string_view GetDisplayName() const override { return "Effects 11"; }
	// FO4: F4CS has a fixed category list without Post-Processing.
	std::string GetCategory() const override { return cs::FeatureCategories::kDisplay; }

	std::string GetFeatureSummary() const override
	{
		return "Effects 11 runs ENBSeries-compatible shaders. In Data/F4SE/Plugins/CommunityShaders, use Effects11/Presets/<Name>/ for standalone presets or Presets/<Name>/ for unified packs. Legacy reads an existing enbseries installation in the game folder or Data. Switching presets leaves those files untouched.";
	}

	bool enableEffect = false;

	/** @brief Whether the active preset hands this feature back to CS through its manifest sceneControl. */
	bool IsHandedOff(E11Handoff::Feature feature) const { return E11Handoff::IsHandedOff(feature); }
	/** @brief Sets the runtime handoff flag. */
	void SetHandedOff(E11Handoff::Feature feature, bool value) { E11Handoff::SetHandedOff(feature, value); }
	/** @brief Whether Effects 11 drives a feature it can hand to CS. */
	bool OwnsFeature(E11Handoff::Feature feature) const { return IsLoaded() && enableEffect && !IsHandedOff(feature); }

	void DrawSettings() override;
	const cs::host::FeatureWindow* GetWindow() override;
	std::span<const cs::host::FeatureHotkey> GetHotkeys() override;
	void Load() override;
	void OnEnabledChanged(bool a_enabled) noexcept override;
	bool PrepareInjectionVariants(std::string& a_error) override;
	// FO4: F4CS creates feature resources here; it has no SetupResources or PostSetupResources.
	void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
	// FO4: F4CS calls this once per world frame on the render thread, where Skyrim called Reset.
	void Prepass() override;
	void WriteSharedFrameData(cs::render::SharedDataCB& a_frame) override;
	cs::render::PresetLighting* LightingSource() noexcept override { return &lighting; }
	void WriteSharedData(cs::render::SharedFeatureDataCB& a_feature, cs::render::FO4SharedDataCB& a_fo4) override;
	cs::settings::LiveSettingsAccess* GetLiveSettings() override { return &live; }
	bool ProducesTelemetry() const override { return true; }
	void CollectTelemetry(cs::telemetry::Sink& a_sink) const override;

	/** @brief Switches between Effects 11 and the pipeline that ran before it; bound to the Effects 11 toggle hotkey. */
	void ToggleEnabled();
	/** @brief UseEffect is on in enbseries.ini, or off and toggled on by the hotkey; does not require a compiled preset. */
	bool IsUseEffectEnabled() const;
	/** @brief Whether the hotkey currently turns the preset's UseEffect around. */
	bool IsToggled() const;
	/** @brief UseEffect on and a compiled preset is ready (Effects 11 actually drives the frame). */
	bool IsPresetEnabled() const;
	// FO4: Feature::IsActive is the framework's runtime state, so the preset state has its own name.
	bool IsPresetActive() const { return presetActive; }

	// FO4: the preset choice is the feature's own live F4CS setting, so the editor reads and writes it here on the UI thread.
	/** @brief The stored preset choice: empty optional when nothing is stored, PresetManager::kLegacyPresetId for Legacy, else a library preset id. */
	std::optional<std::string> GetStoredPreset();
	/** @brief Stores a preset choice, or with an empty optional clears it; Prepass applies it on the next frame. */
	void StorePreset(const std::optional<std::string>& a_id);

	// FO4: a job worker can run the sky update while the render thread draws, so this reads the published WorldSettings and never calls CheckCommonData.
	void OnSkyUpdateColors(RE::Sky* a_sky);
	void CheckCommonData();

	/**
	 * @brief Whether Effects11 wants to replace the vanilla tonemap this frame.
	 *
	 * Does not render anything; refreshes per-frame common data as a side effect.
	 */
	bool WantsTonemapOwnership();

	/**
	 * @brief Runs the ENB effect chain in place of the vanilla tonemap pass.
	 * @param a_context The context about to draw the cinematic pass, with that draw's inputs bound.
	 * @return True only if the chain wrote the output; false means the draw falls
	 *         back to the vanilla pass.
	 */
	bool RenderTonemap(ID3D11DeviceContext* a_context);

private:
	void ApplyPreset();
	/** @brief Matches presetActive to IsPresetEnabled(). */
	void SyncPresetActive();
	/** @brief Clears the main targets of a skyless interior, where the game leaves uncovered pixels untouched. */
	void ClearInteriorBackground();
	void DrawRays();
	void CaptureDrops();
	void WriteMaterialData(cs::render::SharedFeatureDataCB& a_feature, cs::render::FO4SharedDataCB& a_fo4, const struct WorldSettings& a_settings);

	bool presetActive = false;
	bool resourcesReady = false;
	cs::render::PresetLighting lighting;
	bool environmentReady = false;
	bool cloudsReady = false;
	bool flareReady = false, wetReady = false, waterReady = false, materialsReady = false;
	cs::features::effects::Rays rays;
	winrt::com_ptr<ID3DDeviceContextState> rayState;
	std::uint64_t rayFrame = UINT64_MAX;
	std::atomic_uint64_t volumetricFrames{ 0 }, sunRayFrames{ 0 }, moonRayFrames{ 0 }, raySkips{ 0 }, rayFailures{ 0 };
	cs::features::effects::DropScene dropScene;
	std::uint64_t dropRequest = UINT64_MAX;
	std::atomic_uint64_t dropCopies{ 0 }, dropSkips{ 0 };
	cs::engine::OwnedShaderDefineProvider ambientDefines{ cs::features::effects::kAmbientDefines, *this };
	cs::engine::OwnedShaderDefineProvider cloudDefines{ cs::features::effects::kCloudDefines, *this };
	cs::engine::OwnedShaderDefineProvider flareDefines{ cs::features::effects::kFlareDefines, *this };
	cs::engine::OwnedShaderDefineProvider wetDefines{ cs::features::effects::kWetDefines, *this };
	cs::engine::OwnedShaderDefineProvider waterDefines{ cs::features::effects::kWaterDefines, *this };
	cs::engine::OwnedShaderDefineProvider materialDefines{ cs::features::effects::kMaterialDefines, *this };

	cs::settings::LiveSettings<cs::features::effects::kSchema> live;
	std::string selectedPreset;
	uint32_t checkedFrame = UINT32_MAX;      ///< Engine frame CheckCommonData last resolved
	std::atomic_int toggledUseEffect{ -1 };  ///< The UseEffect value the hotkey turned around, or -1
	std::atomic_bool tonemapWanted{ false };
	std::atomic_uint64_t focusFrame{ UINT64_MAX };
	std::atomic_uint64_t unfilteredFrame{ UINT64_MAX };
	bool clearOnExit = false;

	std::atomic_uint64_t presetDraws{ 0 };
	std::atomic_uint64_t fallbackDraws{ 0 };
	std::atomic_uint64_t gammaDraws{ 0 };
	std::atomic_uint64_t focusDraws{ 0 };
	std::atomic_uint64_t blurPasses[4]{};
	std::atomic_uint64_t interiorClears{ 0 };
	std::atomic_uint64_t handoverClears{ 0 };
	std::atomic<DWORD> renderThread{ 0 };
	std::atomic_uint64_t skyUpdates{ 0 };
	std::atomic_uint64_t skyUpdatesOffRenderThread{ 0 };
	std::atomic_uint32_t skySettingsFrame{ 0 };
	std::atomic_uint32_t commonFrame{ UINT32_MAX };
	std::atomic_uint32_t currentWeather{ 0 }, previousWeather{ 0 }, lightingTemplate{ 0 }, roomTemplate{ 0 };
	std::atomic<float> transition{ 0.0f }, hour{ 0.0f }, fov{ 0.0f };
};
