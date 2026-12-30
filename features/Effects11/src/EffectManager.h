#pragma once

#include <array>
#include <functional>
#include <mutex>
#include <optional>
#include <unordered_map>

#include <DearModdingUI/UI.h>
#include <d3d11_1.h>

#include "Effects/ENBAdaptation.h"
#include "Effects/ENBBloom.h"
#include "Effects/ENBDepthOfField.h"
#include "Effects/ENBEffect.h"
#include "Effects/ENBEffectPostPass.h"
#include "Effects/ENBEffectPrePass.h"
#include "Effects/ENBLens.h"
#include "Profiler.h"

enum class TimeOfDay1Index : int
{
	Dawn,
	Sunrise,
	Day,
	Sunset
};

enum class TimeOfDay2Index : int
{
	Dusk,
	Night,
	InteriorDay,
	InteriorNight
};

enum class TimeOfDayFactorIndex : int
{
	Dawn,
	Sunrise,
	Day,
	Sunset,
	Dusk,
	Night,
	Count
};

// Only the seven stages change with a preset. Frame resources belong to the renderer.
struct EffectStages
{
	ENBEffectPrePass enbEffectPrePass;
	ENBDepthOfField enbDepthOfField;
	ENBBloom enbBloom;
	ENBLens enbLens;
	ENBAdaptation enbAdaptation;
	ENBEffect enbEffect;
	ENBEffectPostPass enbEffectPostPass;

	/** @brief Every preset effect, in execution order. */
	auto AllEffects() { return std::to_array<EffectBase*>({ &enbEffectPrePass, &enbDepthOfField, &enbBloom, &enbLens, &enbAdaptation, &enbEffect, &enbEffectPostPass }); }
};

class EffectManager : public EffectStages
{
public:
	static EffectManager& GetSingleton();

	// Effect execution
	/** @brief Runs the effect chain from a_input into textureOutput.
		@return true only if textureOutput was written; false means the caller must fall back to the stock pass. */
	// FO4: the cinematic draw hands over its scene view, the canonical depth and the game's own bloom and luminance; the game draws the real output itself.
	bool ExecuteEffects(ID3D11ShaderResourceView* a_input, ID3D11ShaderResourceView* a_depth, ID3D11ShaderResourceView* a_bloom, ID3D11ShaderResourceView* a_adaptation);

	// FO4: the canonical depth is requested only for a chain that reads it, so the feature asks before the draw.
	/** @brief Whether a technique that will run this frame binds TextureDepth in a vertex or pixel shader. */
	bool NeedsDepth();
	/** @brief Marks the chain as failed with this reason, so IsPresetLoaded is false until the next Apply. */
	void FailChain(std::string a_error) { drawError = std::move(a_error); }

	// FO4: F4CS switches a feature off for the session when it throws, so an error while a preset is read only leaves the chain off
	// until a load succeeds.
	/** @brief Runs a_load, which reads the preset from disk, and keeps the reason when it throws. @return Whether a preset is loaded after it. */
	bool RunLoad(const std::function<void()>& a_load);
	bool Reload(const std::function<void()>& a_load, std::string& a_error);

	// Lifecycle
	void Initialize();

	void Apply();
	void Load();
	/** @brief Saves every effect. @return False when any write failed. */
	bool Save();

	void RegisterSettings();

	// Common variable management
	void UpdateCommonVariablesForEffect(Effect& effect);

	// Common resources shared across effects
	void CreateCommonResources();

	// Shared D3D resources
	winrt::com_ptr<ID3DDeviceContextState> cinematicState;
	winrt::com_ptr<ID3D11Buffer> quadVertexBuffer;
	winrt::com_ptr<ID3D11InputLayout> inputLayout;
	winrt::com_ptr<ID3D11RasterizerState> rasterizerState;
	winrt::com_ptr<ID3D11BlendState> blendState;

	// Copy shader resources
	winrt::com_ptr<ID3D11VertexShader> copyVertexShader;
	winrt::com_ptr<ID3D11PixelShader> copyPixelShader;
	winrt::com_ptr<ID3D11Buffer> ditherConstantBuffer;
	// FO4: pads the game's bloom when it fills only part of its texture; see PadGameBloom.
	winrt::com_ptr<ID3D11PixelShader> padBloomPixelShader;
	winrt::com_ptr<ID3D11Buffer> padBloomConstantBuffer;

	// In-place colour correction is available only with typed FP16 UAV loads and stores.
	winrt::com_ptr<ID3D11ComputeShader> colorCorrectionComputeShader;
	winrt::com_ptr<ID3D11PixelShader> colorCorrectionPixelShader;
	winrt::com_ptr<ID3D11Buffer> colorCorrectionConstantBuffer;

	// FO4: the chain works on its own copy of the cinematic scene, where Skyrim used kMAIN.
	TextureManager::Texture textureOriginal;
	winrt::com_ptr<ID3D11UnorderedAccessView> textureOriginalUAV;
	// FO4: the chain's result for Tonemap.ps.hlsl, where Skyrim wrote the tonemap output target.
	TextureManager::Texture textureOutput;
	// FO4: the canonical cinematic depth of the frame being drawn; null outside ExecuteEffects.
	ID3D11ShaderResourceView* textureDepth = nullptr;
	// FO4: the game's bloom and luminance for a preset with UseOriginalBloom or UseOriginalAdaptation; null outside ExecuteEffects and without the switch.
	ID3D11ShaderResourceView* textureGameBloom = nullptr;
	ID3D11ShaderResourceView* textureGameAdaptation = nullptr;

	static std::string LoadShaderFile(const char* path);
	void CreateQuadGeometry();
	void CreateRenderStates();
	void CreateCopyShaders();
	void CreateColorCorrectionShader();

	// Common variable data (updated once, applied to all effects)
	struct CommonVariableData
	{
		float timer[4];
		float weather[4];     // x/y = current/outgoing weather form IDs (mod index stripped, location-mapped), z = transition, w = game hour
		float enbWeather[4];  // ENB SDK "Weather": x/y = [WEATHERnnn] indices of those weathers (0 = not listed), z/w as weather
		float enbTimeOfDay1[4];
		float enbTimeOfDay2[4];
		float enbNightDayFactor;
		float timeOfDay1[4];
		float timeOfDay2[4];
		float eNightDayFactor;
		float eInteriorFactor;
		float fieldOfView;
		float tempInfo1[4];
		float tempInfo2[4];
		float lightParameters[4];
	} commonData;
	/** @brief Effective weather IDs; commonData.weather mirrors them as floats, which can't hold every form ID exactly. */
	uint32_t currentWeatherID = 0;
	uint32_t previousWeatherID = 0;
	uint32_t frameCount = 0;
	// FO4: what the weather selection read from the game this frame, before preset matching; the feature reports it as telemetry.
	struct GameWeather
	{
		uint32_t current = 0;
		uint32_t previous = 0;
		uint32_t lightingTemplate = 0;
		uint32_t roomTemplate = 0;
		float transition = 0.0f;
		float hour = 0.0f;
		bool valid = false;
	} gameWeather;

	void UpdateCommonData();

	struct SettingIDs
	{
		uint32_t useBloom = 0xFFFFFFFF;
		uint32_t useLens = 0xFFFFFFFF;
		uint32_t useAdaptation = 0xFFFFFFFF;
		uint32_t useDepthOfField = 0xFFFFFFFF;
		uint32_t usePostPass = 0xFFFFFFFF;
		uint32_t usePrePass = 0xFFFFFFFF;
		uint32_t useOriginalBloom = 0xFFFFFFFF;
		uint32_t useOriginalAdaptation = 0xFFFFFFFF;
		uint32_t enableDithering = 0xFFFFFFFF;

		uint32_t enableMultipleWeathers = 0xFFFFFFFF;
		uint32_t enableLocationWeather = 0xFFFFFFFF;

		uint32_t nightTime = 0xFFFFFFFF;
		uint32_t sunriseTime = 0xFFFFFFFF;
		uint32_t dawnDuration = 0xFFFFFFFF;
		uint32_t dayTime = 0xFFFFFFFF;
		uint32_t sunsetTime = 0xFFFFFFFF;
		uint32_t duskDuration = 0xFFFFFFFF;

		uint32_t brightness = 0xFFFFFFFF;
		uint32_t gammaCurve = 0xFFFFFFFF;

		uint32_t enableRain = 0xFFFFFFFF;
	} ids;

	const CommonVariableData& GetCommonData() const { return commonData; }
	/** @brief The weather that dominates the current blend; weather-separated edits are written to it. */
	uint32_t GetDominantWeatherID() const { return commonData.weather[2] > 0.5f ? currentWeatherID : previousWeatherID; }

	bool IsInitialized() const { return initialized && copyVertexShader && copyPixelShader; }

	/** @brief True when a usable preset is present; enbeffect.fx is required, so its absence means no preset.
		Effects11 must stay fully inert in that case, leaving the image untouched. */
	// FO4: a chain that threw while drawing counts as not loaded until it is applied again.
	bool IsPresetLoaded() const { return HasPresetValues() && drawError.empty(); }
	// FO4: a chain that threw while drawing still holds the user's edits, which can be saved.
	/** @brief True when a preset was read completely, even if drawing it failed. */
	bool HasPresetValues() const { return enbEffect.IsCompiled() && loadError.empty(); }
	/** @brief Why the preset stopped or did not load; empty when nothing failed. */
	std::string GetFailure() const;
	/** @brief Reason the selected stages cannot draw or be saved, including live binding changes. */
	std::string ActiveStageError();

	bool performanceMode = false;

	// Texture copy using pixel shader
	/** @return false if nothing was drawn. A custom shader can supply its own b0 in place of the dither parameters. */
	bool CopyTexture(ID3D11ShaderResourceView* source, ID3D11RenderTargetView* destination, bool dither = true,
		ID3D11PixelShader* pixelShader = nullptr, ID3D11Buffer* a_constants = nullptr);

	/** @brief Copies source into distinct destination with CopyResource when full layouts match, else via CopyTexture, leaving no RTV bound. */
	bool CopyToTarget(ID3D11Texture2D* source, ID3D11ShaderResourceView* sourceSRV, ID3D11Texture2D* destination, ID3D11RenderTargetView* destinationRTV);

	/** @brief Correct the unsigned scene on copy, or process an FP16 input in place or from prepass scratch. */
	bool ApplyColorCorrection(ID3D11ShaderResourceView* a_input, bool a_unsignedScene);

	// FO4: the cursor comes from DearModdingUI on the UI thread.
	void SetPointer(const DMUI_PointerState& a_pointer);

	// Error reporting for overlay display
	uint32_t GetFailedEffectCount() const;

private:
	/** @brief Logs the resolved preset location, or why no preset is in use. */
	void LogPresetStatus() const;

	/** @brief Fills ENB tempInfo1 (cursor position, menu flag, button mask) and tempInfo2 (last left/right click). */
	void UpdateCursorData();
	/** @brief Fills ENB LightParameters with the sun's screen position in NDC (xy, -1..1, y up) and visibility (w). */
	void UpdateLightParameters();
	bool UsesGameInput(const EffectBase& a_effect) const;
	bool StageRequested(const EffectBase& a_effect, uint32_t enableSettingID) const;
	template <class Predicate>
	bool AnyActiveTechnique(EffectBase* effect, Predicate&& check);
	/** @brief True if the effect is compiled and its enable setting (if any) is on. */
	bool WillEffectRun(EffectBase& effect, uint32_t enableSettingID);
	/** @brief Sizes textureOriginal and textureOutput to the validated cinematic scene. */
	bool CreateSceneTextures(const D3D11_TEXTURE2D_DESC& sceneDesc, bool& a_resized);
	using StageList = std::array<std::pair<EffectBase*, uint32_t>, 7>;
	/** @brief Every preset effect with its [EFFECT] enable setting, in execution order. */
	StageList Stages();
	bool ExecuteEffect(EffectBase& effect);
	/** @brief Whether an effect that will run this frame binds the camera matrices. */
	bool NeedsCamera();
	/** @brief The game's bloom, copied with its last active texels extended when the game renders it into part of its texture. */
	ID3D11ShaderResourceView* PadGameBloom(ID3D11ShaderResourceView* a_bloom);
	/** @brief Clear all histories on a camera cut, or just the resources written by a changed stage. */
	void ResetHistory(EffectBase* a_stage = nullptr);
	/** @brief In a skyless interior, replaces the weather pair with the weather groups of the cell's and rooms' lighting templates. */
	void SelectInteriorTemplates(float& a_transition);

	bool initialized = false;

	std::string drawError;
	std::string loadError;
	std::optional<uint32_t> lastFrame;
	std::array<std::optional<uint32_t>, std::tuple_size_v<StageList>> previousTechniques{};
	TextureManager::Texture texturePaddedBloom;
	struct DepthReads
	{
		winrt::com_ptr<ID3DX11Effect> effect;
		std::unordered_map<ID3DX11EffectTechnique*, bool> techniques;
	};
	std::unordered_map<const Effect*, DepthReads> depthReads;
	float averageFps = 60.0f;
	std::mutex pointerMutex;
	DMUI_PointerState pointer{};
	float cursorPosition[2] = { 0.5f, 0.5f };
	float lastLeftClick[2] = { 0.5f, 0.5f };
	float lastRightClick[2] = { 0.5f, 0.5f };
};