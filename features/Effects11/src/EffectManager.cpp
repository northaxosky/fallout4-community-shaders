#include "EffectManager.h"

#include "D3D11StateBackup.h"
#include "Effects11.h"
#include "LightingSettings.h"
#include "MaterialSettings.h"
#include "Overlays/PresetOverlays.h"

#include "PresetManager.h"
#include "SettingManager.h"
#include "TextureManager.h"
#include "Utils/Logging.h"
#include "WeatherManager.h"

#include "F4SE/Version.h"
#include "RE/B/BGSLightingTemplate.h"
#include "RE/B/BSExtraData.h"
#include "RE/E/ExtraDataList.h"
#include "RE/P/PlayerCamera.h"
#include "RE/P/PlayerCharacter.h"
#include "RE/S/Sky.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWeather.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/Extent.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameProfiler.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"
#include "Utils/CSUtil.h"
#include "Utils/FileSystem.h"
#include "World/GameTime.h"
#include "World/Sky.h"
#include "World/Weather.h"

#include <DirectXTex.h>
#include <REX/TScopeExit.h>
#include <chrono>
#include <d3dcompiler.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");
}

namespace
{
	using namespace Effects11Util;

	// FO4: ResetHistory clears the side targets UpdateCommonVariablesForEffect binds, so the list is shared.
	const std::string RenderTargets[] = {
		"RenderTargetRGBA32", "RenderTargetRGBA64", "RenderTargetRGBA64F",
		"RenderTargetR16F", "RenderTargetR32F", "RenderTargetRGB32F",
		"RenderTarget1024", "RenderTarget512", "RenderTarget256", "RenderTarget128",
		"RenderTarget64", "RenderTarget32", "RenderTarget16"
	};

	// FX samples the scene, bloom and meter through floating-point Texture2D variables.
	bool IsFloatView(const D3D11_SHADER_RESOURCE_VIEW_DESC& a_view)
	{
		const auto type = DirectX::FormatDataType(a_view.Format);
		return a_view.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D &&
		       (type == DirectX::FORMAT_TYPE_FLOAT || type == DirectX::FORMAT_TYPE_UNORM || type == DirectX::FORMAT_TYPE_SNORM);
	}

	bool CanSample(ID3D11ShaderResourceView* a_view)
	{
		if (!a_view)
			return false;
		D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
		a_view->GetDesc(&desc);
		return IsFloatView(desc);
	}

	// FO4: compare the actual views on the cinematic draw. A resize can invalidate just one of the inputs.
	winrt::com_ptr<ID3D11Texture2D> ReadCinematicTexture(ID3D11ShaderResourceView* a_view, D3D11_TEXTURE2D_DESC& a_desc,
		DXGI_FORMAT a_format = DXGI_FORMAT_UNKNOWN)
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		a_view->GetDesc(&view);
		if (!IsFloatView(view) || view.Texture2D.MostDetailedMip != 0 ||
			(a_format != DXGI_FORMAT_UNKNOWN && view.Format != a_format))
			return {};

		winrt::com_ptr<ID3D11Resource> resource;
		a_view->GetResource(resource.put());
		auto texture = resource.try_as<ID3D11Texture2D>();
		if (!texture)
			return {};
		texture->GetDesc(&a_desc);
		return a_desc.SampleDesc.Count == 1 ? texture : nullptr;
	}

	// FO4: a technique needs the cinematic depth when a vertex or pixel shader of one of its passes binds TextureDepth.
	bool TechniqueReadsDepth(ID3DX11EffectTechnique* a_technique)
	{
		D3DX11_TECHNIQUE_DESC techDesc{};
		if (FAILED(a_technique->GetDesc(&techDesc)))
			return true;

		for (UINT p = 0; p < techDesc.Passes; p++) {
			if (Effect::PassReadsResource(a_technique->GetPassByIndex(p), "TextureDepth"))
				return true;
		}
		return false;
	}

	// FO4: XRMR's optional LNAM is on the room reference, not Sky::extLightingOverride. This layout
	// is known on 1.11.240 only, so SelectInteriorTemplates reads it on that runtime alone.
	struct RoomLighting
	{
		std::byte pad[0x28];
		RE::BGSLightingTemplate* lighting;
	};

	struct ExtraRoomData : RE::BSExtraData
	{
		static constexpr auto TYPE = RE::EXTRA_DATA_TYPE::kRoomRefData;
		RoomLighting* data;
	};

	static_assert(offsetof(RoomLighting, lighting) == 0x28);
	static_assert(offsetof(ExtraRoomData, data) == 0x18);

	uint32_t RoomTemplate(const RE::ObjectRefHandle& a_handle, const RE::TESObjectCELL* a_cell)
	{
		if (!a_handle)
			return 0;
		const auto room = a_handle.get();
		if (!room || room->GetParentCell() != a_cell || !room->extraList)
			return 0;
		const auto* extra = room->extraList->GetByType<ExtraRoomData>();
		const auto* data = extra ? extra->data : nullptr;
		return data && data->lighting ? data->lighting->GetFormID() : 0;
	}
}

EffectManager& EffectManager::GetSingleton()
{
	static EffectManager instance;
	return instance;
}

uint32_t EffectManager::GetFailedEffectCount() const
{
	uint32_t count = 0;
	const Effect* allEffects[] = { &enbEffectPrePass, &enbDepthOfField, &enbBloom, &enbLens, &enbAdaptation, &enbEffect, &enbEffectPostPass };
	for (const auto* effect : allEffects)
		if (effect->IsFilePresent() && !effect->GetErrors().empty())
			count++;
	return count;
}

std::string EffectManager::GetFailure() const
{
	if (!loadError.empty())
		return loadError;
	if (!drawError.empty())
		return drawError;
	return enbEffect.IsFilePresent() && !enbEffect.GetErrors().empty() ? enbEffect.GetErrors().back() : std::string();
}

bool EffectManager::RunLoad(const std::function<void()>& a_load)
{
	loadError.clear();
	try {
		a_load();
		loadError = ActiveStageError();
	} catch (const std::exception& e) {
		loadError = e.what();
	} catch (const winrt::hresult_error& e) {
		loadError = winrt::to_string(e.message());
	} catch (...) {
		loadError = "Unknown error.";
	}
	if (!loadError.empty())
		L->error("[EFFECTS11] The preset could not be read: {}", loadError);
	return IsPresetLoaded();
}

bool EffectManager::Reload(const std::function<void()>& a_load, std::string& a_error)
{
	// Keep the live FX objects, including their histories, away from Unload and RestoreBeforeReload.
	// The overlay resolver uses the addresses of the stages, so restore them in the same slots.
	auto restoreSettings = SettingManager::GetSingleton().CaptureLoadedSettings();
	auto& overlays = Overlays::Manager::GetSingleton();
	auto previousOverlays = overlays.DetachForReload();
	auto& weather = WeatherManager::GetSingleton();
	auto previousWeather = std::exchange(weather, {});
	auto& overrides = PresetManager::GetSingleton().GetOverrides();
	PresetOverrides previousOverrides;
	overrides.Swap(previousOverrides);
	auto previous = std::exchange(static_cast<EffectStages&>(*this), {});
	auto previousDepth = std::move(depthReads);
	const auto previousFrame = lastFrame;
	const bool loaded = RunLoad(a_load);
	if (loaded)
		return true;

	a_error = std::format("The preset was not reloaded. The previous shaders are still active. {}", GetFailure());
	// FX11 variables and techniques borrow the parent effect. Swap whole stages so the rejected
	// variables are destroyed before their parent, just as they are in Effect::Unload.
	std::swap(static_cast<EffectStages&>(*this), previous);
	depthReads = std::move(previousDepth);
	lastFrame = previousFrame;
	loadError.clear();
	drawError.clear();
	restoreSettings();
	overrides.Swap(previousOverrides);
	weather = std::move(previousWeather);
	overlays = std::move(previousOverlays);
	Overlays::RebuildWeatherIndex();
	L->warn("[EFFECTS11] {}", a_error);
	return false;
}

void EffectManager::Initialize()
{
	TextureManager::GetSingleton().Initialize();
	RegisterSettings();
	CreateCommonResources();
	PresetManager::GetSingleton().ReloadActive();

	// Verify all critical common resources are initialized correctly
	struct ResourceCheck
	{
		const void* resource;
		const char* name;
	};

	const ResourceCheck checks[] = {
		{ quadVertexBuffer.get(), "quadVertexBuffer" },
		{ inputLayout.get(), "inputLayout" },
		{ rasterizerState.get(), "rasterizerState" },
		{ blendState.get(), "blendState" },
		{ copyVertexShader.get(), "copyVertexShader" },
		{ copyPixelShader.get(), "copyPixelShader" },
		{ colorCorrectionComputeShader ? static_cast<const void*>(colorCorrectionComputeShader.get()) : colorCorrectionPixelShader.get(), "colorCorrectionShader" },
		{ colorCorrectionConstantBuffer.get(), "colorCorrectionConstantBuffer" },
		{ ditherConstantBuffer.get(), "ditherConstantBuffer" },
		{ padBloomPixelShader.get(), "padBloomPixelShader" },
		{ padBloomConstantBuffer.get(), "padBloomConstantBuffer" },
	};

	bool resourcesValid = true;
	for (const auto& [resource, name] : checks) {
		if (!resource) {
			L->error("[EffectManager] {} failed to initialize", name);
			resourcesValid = false;
		}
	}

	if (!resourcesValid) {
		L->error("[EffectManager] Initialization failed due to missing resources");
		initialized = false;
	} else {
		initialized = true;
	}
}

void EffectManager::LogPresetStatus() const
{
	auto& presetManager = PresetManager::GetSingleton();

	if (IsPresetLoaded()) {
		L->info("[EFFECTS11] Preset loaded from '{}', settings from '{}'",
			Util::PathHelpers::ToUtf8(presetManager.GetEffectDirectory()),
			Util::PathHelpers::ToUtf8(presetManager.GetENBSeriesIniPath()));
		return;
	}

	// Effects11 stays inert without a preset, so make the reason findable
	if (!enbEffect.IsFilePresent()) {
		L->warn("[EFFECTS11] No preset in use: '{}' not found", Util::PathHelpers::ToUtf8(enbEffect.GetFilePath()));
	} else {
		const auto& errors = enbEffect.GetErrors();
		L->error("[EFFECTS11] No preset in use: '{}' failed to load: {}", Util::PathHelpers::ToUtf8(enbEffect.GetFilePath()),
			errors.empty() ? "unknown error" : errors.back());
	}
}

void EffectManager::Apply()
{
	// Overlays must be read before compiling, since #define values are taken from them while preprocessing
	Overlays::Manager::GetSingleton().LoadFiles();
	Overlays::Manager::GetSingleton().ClearCompiledDefines();

	// FO4: a reload gives a chain that failed while drawing another try, and its first frame starts the histories again.
	drawError.clear();
	lastFrame.reset();
	// Reflection holds a reference to each compiled effect, including its textures.
	depthReads.clear();

	enbEffectPrePass.Apply();
	enbDepthOfField.Apply();
	enbBloom.Apply();
	enbLens.Apply();
	enbAdaptation.Apply();
	enbEffect.Apply();
	enbEffectPostPass.Apply();

#ifdef ENABLE_ENB_EXTENDER
	for (auto* effect : AllEffects()) {
		if (effect->IsCompiled())
			effect->LoadWeatherData();
	}
#endif

	Overlays::Manager::GetSingleton().OnStoresLoaded();
	LogPresetStatus();
}

void EffectManager::Load()
{
	Overlays::Manager::GetSingleton().LoadFiles();
	for (auto* effect : AllEffects()) {
		effect->Load();
#ifdef ENABLE_ENB_EXTENDER
		if (effect->IsCompiled())
			effect->LoadWeatherData();
#endif
		effect->UpdateUIVariables();
	}
	Overlays::Manager::GetSingleton().OnStoresLoaded();
}

bool EffectManager::Save()
{
	bool ok = true;
	for (auto* effect : AllEffects())
		ok &= effect->Save();
	return ok;
}

void EffectManager::RegisterSettings()
{
	auto& settingManager = SettingManager::GetSingleton();

	settingManager.RegisterBoolSetting("UseEffect", "GLOBAL", false, false);

	settingManager.RegisterBoolSetting("UseOriginalPostProcessing", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableAdaptation", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableBloom", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableLens", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnablePostPassShader", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableProceduralSun", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableCloudShadows", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableCloudsScattering", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableImageBasedLighting", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableVolumetricRays", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableSunRays", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableMoonRays", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableDepthOfField", "EFFECT", false, false);
	// FO4: Fallout 4 presets switch enbeffectprepass.fx and the game's own depth of field blur with these keys.
	settingManager.RegisterBoolSetting("EnablePrepass", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("DisableGameDepthOfField", "EFFECT", false, false);
	// FO4: Fallout 4 presets hand bloom, adaptation and the image space's colour filter back to the game with these keys, and ask for output dithering.
	settingManager.RegisterBoolSetting("UseOriginalBloom", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("UseOriginalAdaptation", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("UseOriginalColorFilter", "EFFECT", true, false);
	settingManager.RegisterBoolSetting("EnableDithering", "EFFECT", false, false);
	settingManager.RegisterBoolSetting("EnableWater", "EFFECT", false, false);

	settingManager.RegisterFloatSetting("Brightness", "COLORCORRECTION", 1.0f, 0.0f, 10000.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("GammaCurve", "COLORCORRECTION", 1.0f, 1.0f, 2.2f, 0.01f, false);
	// FO4: Fallout 4's enbeffect.fx is compiled for the palette texture or the procedural correction by these keys.
	settingManager.RegisterBoolSetting("UsePaletteTexture", "COLORCORRECTION", false, false);
	settingManager.RegisterBoolSetting("UseProceduralCorrection", "COLORCORRECTION", false, false);

	settingManager.RegisterBoolSetting("EnableMultipleWeathers", "WEATHER", false, false);
	settingManager.RegisterBoolSetting("EnableLocationWeather", "WEATHER", false, false);

	settingManager.RegisterFloatSetting("DawnDuration", "TIMEOFDAY", 2.0f, 0.1f, 6.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("SunriseTime", "TIMEOFDAY", 7.0f, 2.0f, 12.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("DayTime", "TIMEOFDAY", 13.0f, 0.0f, 24.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("SunsetTime", "TIMEOFDAY", 19.0f, 0.0f, 23.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("DuskDuration", "TIMEOFDAY", 2.0f, 0.1f, 6.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("NightTime", "TIMEOFDAY", 1.0f, 0.0f, 24.0f, 0.01f, false);

	settingManager.RegisterFloatSetting("AdaptationSensitivity", "ADAPTATION", 0.5f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("AdaptationTime", "ADAPTATION", 1.0f, 0.05f, 100.0f, 0.01f, false);
	settingManager.RegisterBoolSetting("ForceMinMaxValues", "ADAPTATION", false, false);
	settingManager.RegisterFloatSetting("AdaptationMin", "ADAPTATION", 0.1f, 0.0f, 65536.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("AdaptationMax", "ADAPTATION", 10.0f, 0.0f, 65536.0f, 0.01f, false);

	settingManager.RegisterFloatSetting("FocusingTime", "DEPTHOFFIELD", 1.0f, 0.1f, 10.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("ApertureTime", "DEPTHOFFIELD", 1.0f, 0.1f, 10.0f, 0.01f, false);

	settingManager.RegisterTimeOfDaySetting("Brightness", "WATER", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("WavesAmplitude", "WATER", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterFloatSetting("Muddiness", "WATER", 1.0f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("SunLightingMultiplier", "WATER", 0.0f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("SunSpecularMultiplier", "WATER", 1.0f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("FresnelMin", "WATER", 0.0f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("FresnelMax", "WATER", 1.0f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("FresnelMultiplier", "WATER", 1.0f, 0.0f, 4.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("ReflectionAmount", "WATER", 1.0f, 0.0f, 1.0f, 0.01f, false);

	settingManager.RegisterTimeOfDaySetting("Intensity", "FIRE", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Curve", "FIRE", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.SetSettingLegacyKey("Intensity", "FIRE", "FireIntensity");
	settingManager.SetSettingLegacyKey("Curve", "FIRE", "FireCurve");

	settingManager.RegisterTimeOfDaySetting("Amount", "BLOOM", 0.1f, 0.0f, 10.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("Amount", "LENS", 1.0f, 0.0f, 10.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("DirectLightingIntensity", "ENVIRONMENT", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("DirectLightingCurve", "ENVIRONMENT", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("DirectLightingDesaturation", "ENVIRONMENT", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("AmbientLightingIntensity", "ENVIRONMENT", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("AmbientLightingDesaturation", "ENVIRONMENT", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("PointLightingIntensity", "ENVIRONMENT", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("PointLightingCurve", "ENVIRONMENT", 1.0f, 0.1f, 4.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("PointLightingDesaturation", "ENVIRONMENT", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("DirectLightingColorFilter", "ENVIRONMENT", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("DirectLightingColorFilterAmount", "ENVIRONMENT", 0.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("FogColorMultiplier", "ENVIRONMENT", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("FogColorCurve", "ENVIRONMENT", 1.0f, 0.0f, 8.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("FogAmountMultiplier", "ENVIRONMENT", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("FogCurveMultiplier", "ENVIRONMENT", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("FogColorFilter", "ENVIRONMENT", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("FogColorFilterAmount", "ENVIRONMENT", 0.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("ColorPow", "ENVIRONMENT", 1.0f, 1.0f, 2.2f, 0.01f, true);

	// FO4 presets control the two fog layers and their sun glare separately.
	settingManager.RegisterTimeOfDaySetting("DistanceFade", "FOG", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("VerticalFade", "FOG", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("DistanceColorMultiplier", "FOG", 1.0f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("VerticalColorMultiplier", "FOG", 1.0f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SunIntensity", "FOG", 1.0f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SunDesaturation", "FOG", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("SunColorFilter", "FOG", { 1.0f, 1.0f, 1.0f }, true);

	settingManager.RegisterBoolSetting("Enable", "SKY", true, false);
	settingManager.RegisterBoolSetting("ApplyFilter", "GAMEVOLUMETRICRAYS", true, false);
	settingManager.RegisterBoolSetting("DisableWrongSkyMath", "SKY", false, false);
	settingManager.RegisterBoolSetting("FixBlackCrush", "SKY", false, false);
	settingManager.RegisterTimeOfDaySetting("GradientIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("GradientDesaturation", "SKY", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("GradientTopIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("GradientTopCurve", "SKY", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("GradientTopColorFilter", "SKY", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("GradientMiddleIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("GradientMiddleCurve", "SKY", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("GradientMiddleColorFilter", "SKY", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("GradientHorizonIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("GradientHorizonCurve", "SKY", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("GradientHorizonColorFilter", "SKY", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("CloudsIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsCurve", "SKY", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsDesaturation", "SKY", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsOpacity", "SKY", 1.0f, 0.0f, 5.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("CloudsColorFilter", "SKY", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("SunIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SunDesaturation", "SKY", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("SunColorFilter", "SKY", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("MoonIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("MoonDesaturation", "SKY", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("MoonColorFilter", "SKY", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("MoonCurve", "SKY", 1.0f, 1.0f, 3.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("StarsIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("StarsCurve", "SKY", 1.0f, 1.0f, 4.0f, 0.01f, true);
	settingManager.RegisterBoolSetting("EnableAnimatedStars", "SKY", false, false);
	settingManager.RegisterFloatSetting("StarsAnimationTime", "SKY", 0.3f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("StarsAnimationDensity", "SKY", 10.0f, 0.0f, 10.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("StarsAnimationIntensity", "SKY", 10.0f, 0.0f, 10.0f, 0.01f, false);
	settingManager.RegisterTimeOfDaySetting("AuroraBorealisIntensity", "SKY", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("AuroraBorealisCurve", "SKY", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsVertexAlphaBoost", "SKY", 0.0f, 0.0f, 2.0f, 0.01f, true);
	settingManager.RegisterFloatSetting("CloudsEdgeClamp", "SKY", 0.5f, 0.05f, 8.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("CloudsEdgeIntensity", "SKY", 2.0f, 0.0f, 30000.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("CloudsEdgeFadeRange", "SKY", 1.0f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterTimeOfDaySetting("CloudsEdgeMoonMultiplier", "SKY", 2.0f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterBoolSetting("UseProceduralGradientWeights", "SKY", false, false);
	settingManager.RegisterTimeOfDaySetting("ProceduralGradientWeightCurve", "SKY", 4.0f, 1.0f, 32.0f, 0.01f, true);

	settingManager.RegisterFloatSetting("Size", "PROCEDURALSUN", 1.0f, 0.0f, 12.0f, 0.01f, false);
	settingManager.RegisterFloatSetting("EdgeSoftness", "PROCEDURALSUN", 0.4f, 0.0f, 1.0f, 0.01f, false);
	settingManager.RegisterTimeOfDaySetting("GlowIntensity", "PROCEDURALSUN", 0.4f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("GlowCurve", "PROCEDURALSUN", 10.0f, 0.0f, 100.0f, 0.01f, true);

	settingManager.RegisterBoolSetting("EnableCloudsLightingFromMoon", "SKYSCATTERING", true, false);
	settingManager.RegisterBoolSetting("CalculateCloudsEdgeFromScattering", "SKYSCATTERING", false, false);
	settingManager.RegisterBoolSetting("EnableCloudsEdge", "SKYSCATTERING", true, false);
	settingManager.RegisterTimeOfDaySetting("AtmosphereThickness", "SKYSCATTERING", 1.0f, 0.05f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("HorizonRange", "SKYSCATTERING", 0.5f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Intensity", "SKYSCATTERING", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Amount", "SKYSCATTERING", 0.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("DustVolume", "SKYSCATTERING", 0.2f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("DustDensity", "SKYSCATTERING", 0.2f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("DustDarkening", "SKYSCATTERING", 0.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("ShadowAmount", "SKYSCATTERING", 0.3f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("ColorFromSun", "SKYSCATTERING", 0.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("ScatteringColor", "SKYSCATTERING", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterTimeOfDaySetting("AirGlowIntensity", "SKYSCATTERING", 0.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("AirGlowRange", "SKYSCATTERING", 0.2f, 0.05f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SunGlowIntensity", "SKYSCATTERING", 0.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SunGlowRange", "SKYSCATTERING", 0.2f, 0.05f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("MoonGlowAmount", "SKYSCATTERING", 0.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("MoonGlowRange", "SKYSCATTERING", 0.2f, 0.1f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsLightingSunMultiplier", "SKYSCATTERING", 0.0f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsLightingSunMinIntensity", "SKYSCATTERING", 0.1f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsLightingMoonIntensity", "SKYSCATTERING", 0.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsLightingDensity", "SKYSCATTERING", 1.0f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsLightingDesaturation", "SKYSCATTERING", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("CloudsLightingForwardScattering", "SKYSCATTERING", 0.0f, 0.0f, 5.0f, 0.01f, true);

	settingManager.RegisterBoolSetting("EnableLighting", "VOLUMETRICFOG", false, false);
	settingManager.RegisterBoolSetting("EnableShadows", "VOLUMETRICFOG", true, false);
	settingManager.RegisterTimeOfDaySetting("Intensity", "VOLUMETRICFOG", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Curve", "VOLUMETRICFOG", 1.0f, 0.1f, 8.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("ShadowAmount", "VOLUMETRICFOG", 0.5f, 0.0f, 0.8f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Opacity", "VOLUMETRICFOG", 1.0f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("ColorFilter", "VOLUMETRICFOG", { 1.0f, 1.0f, 1.0f }, true);

	settingManager.RegisterTimeOfDaySetting("MultiplicativeAmount", "IMAGEBASEDLIGHTING", 0.0f, 0.0f, 10.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("GlowIntensity", "SUNGLARE", 1.0f, 0.0f, 1000.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("Intensity", "PARTICLE", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("LightingInfluence", "PARTICLE", 0.5f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("AmbientInfluence", "PARTICLE", 0.5f, 0.0f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("PointLightingInfluence", "PARTICLE", 1.0f, 0.0f, 10.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("Intensity", "LIGHTSPRITE", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Curve", "LIGHTSPRITE", 1.0f, 0.1f, 8.0f, 0.01f, true);

	settingManager.RegisterBoolSetting("Enable", "RAIN", true, false);
	settingManager.RegisterTimeOfDaySetting("MotionStretch", "RAIN", 0.28f, 0.0f, 1.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("MotionTransparency", "RAIN", 0.1f, 0.0f, 1.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("Amount", "CLOUDSHADOWS", 0.5f, 0.0f, 4.0f, 0.01f, true);

	settingManager.RegisterTimeOfDaySetting("Intensity", "GAMEVOLUMETRICRAYS", 1.0f, 0.0f, 1000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("RangeFactor", "GAMEVOLUMETRICRAYS", 1.0f, 0.0f, 100.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Desaturation", "GAMEVOLUMETRICRAYS", 0.0f, -1.0f, 1.0f, 0.01f, true);
	settingManager.RegisterColorTimeOfDaySetting("ColorFilter", "GAMEVOLUMETRICRAYS", { 1.0f, 1.0f, 1.0f }, true);
	settingManager.RegisterBoolSetting("DisableGameDithering", "GAMEVOLUMETRICRAYS", false, false);

	settingManager.RegisterFloatSetting("Quality", "VOLUMETRICRAYS", 0.0f, -1.0f, 2.0f, 1.0f, false);
	settingManager.RegisterTimeOfDaySetting("Intensity", "VOLUMETRICRAYS", 0.2f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("Density", "VOLUMETRICRAYS", 1.0f, 0.1f, 10.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SkyColorAmount", "VOLUMETRICRAYS", 0.5f, 0.0f, 100.0f, 0.01f, true);

	settingManager.RegisterBoolSetting("UseLinearMath", "RAYS", false, false);
	settingManager.RegisterFloatSetting("Quality", "RAYS", 2.0f, -2.0f, 2.0f, 1.0f, false);
	settingManager.RegisterFloatSetting("Type", "RAYS", 0.0f, 0.0f, 4.0f, 1.0f, false);
	settingManager.RegisterFloatSetting("MoonType", "RAYS", 0.0f, 0.0f, 4.0f, 1.0f, false);
	settingManager.RegisterTimeOfDaySetting("SunRaysMultiplier", "RAYS", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("MoonRaysMultiplier", "RAYS", 1.0f, 0.0f, 30000.0f, 0.01f, true);
	settingManager.RegisterTimeOfDaySetting("SkyColorAmount", "RAYS", 0.0f, 0.0f, 100.0f, 0.01f, true);

	E11Lighting::Register(settingManager);
	E11Materials::Register(settingManager);

	settingManager.SetCategoryDependency("BLOOM", "EnableBloom", "EFFECT");
	settingManager.SetCategoryDependency("LENS", "EnableLens", "EFFECT");
	settingManager.SetCategoryDependency("ADAPTATION", "EnableAdaptation", "EFFECT");
	settingManager.SetCategoryDependency("PROCEDURALSUN", "EnableProceduralSun", "EFFECT");
	settingManager.SetCategoryDependency("CLOUDSHADOWS", "EnableCloudShadows", "EFFECT");
	settingManager.SetCategoryDependency("SKYSCATTERING", "EnableCloudsScattering", "EFFECT");
	settingManager.SetCategoryDependency("IMAGEBASEDLIGHTING", "EnableImageBasedLighting", "EFFECT");
	settingManager.SetCategoryDependency("VOLUMETRICRAYS", "EnableVolumetricRays", "EFFECT");

	settingManager.SetSettingDependency("ProceduralGradientWeightCurve", "SKY", "UseProceduralGradientWeights", "SKY");
	settingManager.SetSettingDependency("Desaturation", "GAMEVOLUMETRICRAYS", "ApplyFilter", "GAMEVOLUMETRICRAYS");
	settingManager.SetSettingDependency("ColorFilter", "GAMEVOLUMETRICRAYS", "ApplyFilter", "GAMEVOLUMETRICRAYS");
	settingManager.SetSettingDependency("StarsAnimationTime", "SKY", "EnableAnimatedStars", "SKY");
	settingManager.SetSettingDependency("StarsAnimationDensity", "SKY", "EnableAnimatedStars", "SKY");
	settingManager.SetSettingDependency("StarsAnimationIntensity", "SKY", "EnableAnimatedStars", "SKY");
	settingManager.SetSettingDependency("AdaptationMin", "ADAPTATION", "ForceMinMaxValues", "ADAPTATION");
	settingManager.SetSettingDependency("AdaptationMax", "ADAPTATION", "ForceMinMaxValues", "ADAPTATION");

	settingManager.SetCategoryExteriorOnly("RAIN", true);
	settingManager.SetCategoryExteriorOnly("SKYLIGHTING", true);
	settingManager.SetCategoryExteriorOnly("CLOUDSHADOWS", true);
	settingManager.SetCategoryExteriorOnly("IMAGEBASEDLIGHTING", true);
	settingManager.SetCategoryExteriorOnly("VOLUMETRICRAYS", true);
	settingManager.SetCategoryExteriorOnly("RAYS", true);
	settingManager.SetCategoryExteriorOnly("SKYSCATTERING", true);
	settingManager.SetCategoryExteriorOnly("GAMEVOLUMETRICRAYS", true);

	// Cache IDs for performance
	ids.useBloom = settingManager.GetSettingID("EnableBloom", "EFFECT");
	ids.useLens = settingManager.GetSettingID("EnableLens", "EFFECT");
	ids.useAdaptation = settingManager.GetSettingID("EnableAdaptation", "EFFECT");
	ids.usePostPass = settingManager.GetSettingID("EnablePostPassShader", "EFFECT");
	ids.useDepthOfField = settingManager.GetSettingID("EnableDepthOfField", "EFFECT");
	ids.usePrePass = settingManager.GetSettingID("EnablePrepass", "EFFECT");
	ids.useOriginalBloom = settingManager.GetSettingID("UseOriginalBloom", "EFFECT");
	ids.useOriginalAdaptation = settingManager.GetSettingID("UseOriginalAdaptation", "EFFECT");
	ids.enableDithering = settingManager.GetSettingID("EnableDithering", "EFFECT");

	ids.enableMultipleWeathers = settingManager.GetSettingID("EnableMultipleWeathers", "WEATHER");
	ids.enableLocationWeather = settingManager.GetSettingID("EnableLocationWeather", "WEATHER");

	ids.nightTime = settingManager.GetSettingID("NightTime", "TIMEOFDAY");
	ids.sunriseTime = settingManager.GetSettingID("SunriseTime", "TIMEOFDAY");
	ids.dawnDuration = settingManager.GetSettingID("DawnDuration", "TIMEOFDAY");
	ids.dayTime = settingManager.GetSettingID("DayTime", "TIMEOFDAY");
	ids.sunsetTime = settingManager.GetSettingID("SunsetTime", "TIMEOFDAY");
	ids.duskDuration = settingManager.GetSettingID("DuskDuration", "TIMEOFDAY");

	ids.brightness = settingManager.GetSettingID("Brightness", "COLORCORRECTION");
	ids.gammaCurve = settingManager.GetSettingID("GammaCurve", "COLORCORRECTION");

	ids.enableRain = settingManager.GetSettingID("Enable", "RAIN");
}

bool EffectManager::ExecuteEffect(EffectBase& a_effect)
{
#ifdef ENABLE_ENB_EXTENDER
	a_effect.ApplyWeatherBlending();
	a_effect.ApplyTimeOfDayInterpolation();
#endif
	UpdateCommonVariablesForEffect(a_effect);
	a_effect.UpdateExternBindings();
	a_effect.UpdateEffectVariables();
	const bool drawn = a_effect.ExecuteChecked();
	// A write mask or a scissor in one FX file must not affect the next.
	if (a_effect.ChangesRenderState()) {
		auto* context = cs::engine::GetImmediateContext();
		context->RSSetState(rasterizerState.get());
		context->OMSetBlendState(blendState.get(), nullptr, UINT_MAX);
		context->OMSetDepthStencilState(nullptr, 0);
	}
	return drawn;
}

bool EffectManager::ExecuteEffects(ID3D11ShaderResourceView* a_input, ID3D11ShaderResourceView* a_depth, ID3D11ShaderResourceView* a_bloom, ID3D11ShaderResourceView* a_adaptation)
{
	if (!initialized)
		return false;

	auto context = cs::engine::GetImmediateContext();

	// Without the copy shaders the result cannot reach textureOutput,
	// so leave the frame to the stock pass before touching textureOriginal
	if (!rasterizerState || !blendState || !quadVertexBuffer || !inputLayout || !a_input || !copyVertexShader || !copyPixelShader)
		return false;

	// Without a preset nothing writes TextureSDRTemp, so the output would be copied from a
	// never-written texture, i.e. a black screen
	// A live edit can select an invalid stage. Keep the editor usable so it can be reversed.
	if (!IsPresetLoaded() || !ActiveStageError().empty())
		return false;

	D3D11_TEXTURE2D_DESC sceneDesc{};
	const auto sceneTexture = ReadCinematicTexture(a_input, sceneDesc);
	if (!sceneTexture)
		return false;
	if (a_depth) {
		D3D11_TEXTURE2D_DESC depthDesc{};
		if (!ReadCinematicTexture(a_depth, depthDesc, DXGI_FORMAT_R32_FLOAT) ||
			depthDesc.Width != sceneDesc.Width || depthDesc.Height != sceneDesc.Height)
			a_depth = nullptr;
	}

	// FO4: the game's curve draws the frame when the chain would read a depth, camera, bloom or luminance input the game did not give.
	auto& settingManager = SettingManager::GetSingleton();
	const bool originalBloom = settingManager.GetValue<bool>(ids.useOriginalBloom);
	const bool originalAdaptation = settingManager.GetValue<bool>(ids.useOriginalAdaptation);
	if ((!a_depth && NeedsDepth()) || (NeedsCamera() && !cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount())) ||
		(originalBloom && !CanSample(a_bloom)) || (originalAdaptation && !CanSample(a_adaptation)))
		return false;

	bool resized = false;
	if (!CreateSceneTextures(sceneDesc, resized))
		return false;

	// FO4: the game can draw the cinematic pass again within a frame; the chain runs once and the later draws read the output it left.
	const auto frameState = cs::render::GetFrameState();
	if (!resized && lastFrame == frameState.engineFrame)
		return true;

	const D3D11FullStateBackup stateBackup{ context, cinematicState.get() };
	if (!stateBackup.IsActive())
		return false;
	const REX::TScopeExit clearInputs{ [&] { textureDepth = textureGameBloom = textureGameAdaptation = nullptr; } };

	// FO4: a resize, a game reset, the first frame and a skipped frame all leave histories that describe another image.
	const bool historyReset = resized || frameState.HasReset() || !lastFrame || *lastFrame + 1 != frameState.engineFrame;
	// Only a completed output may be reused or advance the histories, even on a second draw in this frame.
	lastFrame.reset();

	// FO4: an effect's own textures can be sized from the common ones (the postpass scratch copy), so they are made again when the scene size changes.
	if (resized) {
		for (auto* effect : AllEffects()) {
			if (effect->IsCompiled())
				effect->CreateEffectTextures();
		}
	}

	// FO4: fixed-amplitude noise in linear HDR is visible in dark scenes after tonemapping.
	// Copy a neutral unsigned input unchanged. Apply manual settings on that same copy.
	const bool unsignedScene = sceneDesc.Format == DXGI_FORMAT_R11G11B10_FLOAT;
	const bool correctScene = !unsignedScene || settingManager.GetValue<float>(ids.brightness) != 1.0f ||
	                          settingManager.GetValue<float>(ids.gammaCurve) != 1.0f;
	auto& textureManager = TextureManager::GetSingleton();
	auto* correctionInput = a_input;
	const bool correctOnCopy = unsignedScene && correctScene && colorCorrectionPixelShader;
	if (!correctOnCopy) {
		// The FP16 pixel fallback needs a distinct input to avoid reading its own target.
		auto* scene = correctScene && !colorCorrectionComputeShader ? textureManager.GetCommonTexture("TextureHDRTemp") : &textureOriginal;
		if (!scene || !CopyToTarget(sceneTexture.get(), a_input, scene->texture.get(), scene->rtv.get()))
			return false;
		correctionInput = scene->srv.get();
	}

	// Set our render state
	context->RSSetState(rasterizerState.get());
	context->OMSetBlendState(blendState.get(), nullptr, 0xFFFFFFFF);
	context->OMSetDepthStencilState(nullptr, 0);

	UINT stride = sizeof(float) * 5;
	UINT offset = 0;
	ID3D11Buffer* vertexBuffers[] = { quadVertexBuffer.get() };
	context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
	context->IASetInputLayout(inputLayout.get());
	context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

	constexpr std::string_view correctionPass = "Effects11::ColorCorrection";
	if (correctScene) {
		const bool profiled = cs::render::profiling::BeginPass(correctionPass);
		const bool corrected = ApplyColorCorrection(correctionInput, unsignedScene);
		if (profiled)
			cs::render::profiling::EndPass();
		if (!corrected)
			return false;
	} else {
		cs::render::profiling::GetProfiler().MarkPassSkipped(correctionPass);
	}

	textureDepth = a_depth;
	textureGameBloom = originalBloom ? PadGameBloom(a_bloom) : nullptr;
	if (originalBloom && !textureGameBloom)
		return false;
	textureGameAdaptation = originalAdaptation ? a_adaptation : nullptr;

	if (historyReset)
		ResetHistory();

	// FO4: a stage can stop while the rest of the chain keeps running. Clear its
	// history before any other pass can read it, including on a technique switch.
	// A helper disabled by a shader control may deliberately hold the meter.
	const auto stages = Stages();
	decltype(previousTechniques) active{};
	for (size_t i = 0; i < stages.size(); ++i) {
		const auto& [effect, setting] = stages[i];
		if (WillEffectRun(*effect, setting))
			active[i] = effect == &enbEffect ? enbEffect.GetImageTechniqueIndex() : effect->selectedTechniqueIndex;
		if (!historyReset && previousTechniques[i] != active[i])
			ResetHistory(effect);
	}

	// The prepass and depth of field finish before the first downsample consumer.
	bool downsampled = false;
	for (size_t i = 0; i < stages.size(); ++i) {
		auto* effect = stages[i].first;
		if (active[i]) {
			if (!downsampled && (effect == &enbBloom || effect == &enbLens || effect == &enbAdaptation)) {
				if (!textureManager.UpdateDownsampledTexture(textureOriginal.srv.get()))
					return false;
				downsampled = true;
			}
			if (!ExecuteEffect(*effect))
				return false;
		}
		// A side target is not a tone-mapped image. Leave the linear scene for ISHDR on a failed draw.
		if (effect == &enbEffect && (!active[i] || !enbEffect.WroteImage()))
			return false;
	}

	auto* textureSDRTemp = textureManager.GetCommonTexture("TextureSDRTemp");
	bool wroteOutput = false;
	if (textureSDRTemp && textureOutput.rtv) {
		const bool profiled = cs::render::profiling::BeginPass("Effects11::CopyToOutput");
		// FO4: ENB for Fallout 4 dithers the output only for a preset that sets EnableDithering.
		wroteOutput = CopyTexture(textureSDRTemp->srv.get(), textureOutput.rtv.get(), settingManager.GetValue<bool>(ids.enableDithering));
		if (profiled)
			cs::render::profiling::EndPass();
	}

	if (wroteOutput) {
		lastFrame = frameState.engineFrame;
		previousTechniques = active;
	}

	return wroteOutput;
}

// FO4: Skyrim's chain worked on the engine's kMAIN target and wrote the tonemap output target; here both are the chain's own.
bool EffectManager::CreateSceneTextures(const D3D11_TEXTURE2D_DESC& sceneDesc, bool& a_resized)
{
	// FO4: Fallout 4 can render the scene at another resolution than the output, so the common textures follow the scene texture before any effect asks for one.
	TextureManager::GetSingleton().SetSceneSize(sceneDesc.Width, sceneDesc.Height);

	if (textureOriginal.texture && textureOriginal.rtv && textureOriginal.srv && (!colorCorrectionComputeShader || textureOriginalUAV) &&
		textureOutput.texture && textureOutput.rtv && textureOutput.srv) {
		D3D11_TEXTURE2D_DESC texDesc{};
		textureOriginal.texture->GetDesc(&texDesc);
		if (texDesc.Width == sceneDesc.Width && texDesc.Height == sceneDesc.Height)
			return true;
	}

	a_resized = true;
	textureOriginal = {};
	textureOriginalUAV = nullptr;
	textureOutput = {};

	D3D11_TEXTURE2D_DESC texDesc = {};
	texDesc.Width = sceneDesc.Width;
	texDesc.Height = sceneDesc.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	texDesc.SampleDesc.Count = 1;
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	auto device = cs::engine::GetDevice();
	if (colorCorrectionComputeShader) {
		texDesc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
		if (FAILED(device->CreateTexture2D(&texDesc, nullptr, textureOriginal.texture.put())) ||
			FAILED(device->CreateUnorderedAccessView(textureOriginal.texture.get(), nullptr, textureOriginalUAV.put()))) {
			if (!colorCorrectionPixelShader)
				return false;
			L->warn("[EFFECTS11] Failed to create FP16 UAV, using pixel colour correction");
			colorCorrectionComputeShader = nullptr;
			textureOriginal.texture = nullptr;
			texDesc.BindFlags &= ~D3D11_BIND_UNORDERED_ACCESS;
		}
	}
	if (!textureOriginal.texture)
		DX::ThrowIfFailed(device->CreateTexture2D(&texDesc, nullptr, textureOriginal.texture.put()));
	DX::ThrowIfFailed(device->CreateRenderTargetView(textureOriginal.texture.get(), nullptr, textureOriginal.rtv.put()));
	DX::ThrowIfFailed(device->CreateShaderResourceView(textureOriginal.texture.get(), nullptr, textureOriginal.srv.put()));
	cs::render::annotation::SetName(textureOriginal.texture.get(), "EffectManager::TextureOriginal");

	textureOutput = TextureManager::CreateTexture(sceneDesc.Width, sceneDesc.Height, DXGI_FORMAT_R10G10B10A2_UNORM, "EffectManager::TextureOutput");
	return true;
}

std::string EffectManager::LoadShaderFile(const char* path)
{
	std::ifstream ifs(path, std::ios::binary);
	if (!ifs.is_open()) {
		L->error("[EFFECTS11] Failed to open shader file: {}", path);
		return {};
	}
	return { std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>() };
}

void EffectManager::CreateCommonResources()
{
	cinematicState = cs::render::CreateContextState(cs::engine::GetDevice());
	CreateQuadGeometry();
	CreateRenderStates();
	CreateCopyShaders();
	CreateColorCorrectionShader();
}

void EffectManager::CreateQuadGeometry()
{
	// Create a fullscreen quad vertex buffer that all effects can share
	struct QuadVertex
	{
		float position[3];
		float texCoord[2];
	};

	QuadVertex vertices[] = {
		{ { -1.0f, -1.0f, 0.0f }, { 0.0f, 1.0f } },  // Bottom left
		{ { -1.0f, 1.0f, 0.0f }, { 0.0f, 0.0f } },   // Top left
		{ { 1.0f, -1.0f, 0.0f }, { 1.0f, 1.0f } },   // Bottom right
		{ { 1.0f, 1.0f, 0.0f }, { 1.0f, 0.0f } }     // Top right
	};

	D3D11_BUFFER_DESC bufferDesc = {};
	bufferDesc.Usage = D3D11_USAGE_DEFAULT;
	bufferDesc.ByteWidth = sizeof(vertices);
	bufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	bufferDesc.CPUAccessFlags = 0;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = vertices;

	DX::ThrowIfFailed(cs::engine::GetDevice()->CreateBuffer(&bufferDesc, &initData, quadVertexBuffer.put()));
	cs::render::annotation::SetName(quadVertexBuffer.get(), "EffectManager::QuadVertexBuffer");

	// Create input layout for ENB post-processing
	D3D11_INPUT_ELEMENT_DESC inputElementDescs[] = {
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};

	auto vertexShaderSource = LoadShaderFile("Data\\Shaders\\Effects11\\QuadVS.hlsl");
	if (vertexShaderSource.empty())
		return;

	winrt::com_ptr<ID3DBlob> vertexShaderBlob;
	winrt::com_ptr<ID3DBlob> errorBlob;
	HRESULT hr = D3DCompile(vertexShaderSource.data(), vertexShaderSource.size(), "QuadVS.hlsl", nullptr, nullptr,
		"main", "vs_4_0", 0, 0, vertexShaderBlob.put(), errorBlob.put());

	if (FAILED(hr)) {
		if (errorBlob) {
			L->error("[EFFECTS11] Failed to compile input layout vertex shader: {}", static_cast<char*>(errorBlob->GetBufferPointer()));
		}
		return;
	}

	hr = cs::engine::GetDevice()->CreateInputLayout(inputElementDescs, ARRAYSIZE(inputElementDescs),
		vertexShaderBlob->GetBufferPointer(),
		vertexShaderBlob->GetBufferSize(),
		inputLayout.put());
	if (FAILED(hr)) {
		L->error("[EFFECTS11] Failed to create shared input layout for ENB effects");
	}
	cs::render::annotation::SetName(inputLayout.get(), "EffectManager::InputLayout");
}

void EffectManager::CreateRenderStates()
{
	// Rasterizer state for fullscreen quads
	D3D11_RASTERIZER_DESC rastDesc = {};
	rastDesc.FillMode = D3D11_FILL_SOLID;
	rastDesc.CullMode = D3D11_CULL_NONE;
	rastDesc.FrontCounterClockwise = FALSE;
	rastDesc.DepthBias = 0;
	rastDesc.DepthBiasClamp = 0.0f;
	rastDesc.SlopeScaledDepthBias = 0.0f;
	rastDesc.DepthClipEnable = TRUE;
	rastDesc.ScissorEnable = FALSE;
	rastDesc.MultisampleEnable = FALSE;
	rastDesc.AntialiasedLineEnable = FALSE;

	DX::ThrowIfFailed(cs::engine::GetDevice()->CreateRasterizerState(&rastDesc, rasterizerState.put()));
	cs::render::annotation::SetName(rasterizerState.get(), "EffectManager::RasterizerState");

	// Blend state for standard rendering (no blending)
	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.AlphaToCoverageEnable = FALSE;
	blendDesc.IndependentBlendEnable = FALSE;
	blendDesc.RenderTarget[0].BlendEnable = FALSE;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	DX::ThrowIfFailed(cs::engine::GetDevice()->CreateBlendState(&blendDesc, blendState.put()));
	cs::render::annotation::SetName(blendState.get(), "EffectManager::BlendState");
}

void EffectManager::CreateCopyShaders()
{
	auto vertexShaderSource = LoadShaderFile("Data\\Shaders\\Effects11\\QuadVS.hlsl");
	if (vertexShaderSource.empty())
		return;

	winrt::com_ptr<ID3DBlob> vsBlob, errorBlob;
	HRESULT hr = D3DCompile(vertexShaderSource.data(), vertexShaderSource.size(), "QuadVS.hlsl", nullptr, nullptr,
		"main", "vs_4_0", 0, 0, vsBlob.put(), errorBlob.put());

	if (FAILED(hr)) {
		if (errorBlob) {
			L->error("[EFFECTS11] Failed to compile copy vertex shader: {}", static_cast<char*>(errorBlob->GetBufferPointer()));
		}
		return;
	}

	hr = cs::engine::GetDevice()->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, copyVertexShader.put());
	if (FAILED(hr)) {
		L->error("[EFFECTS11] Failed to create copy vertex shader");
		return;
	}
	cs::render::annotation::SetName(copyVertexShader.get(), "EffectManager::CopyVS");

	auto pixelShaderSource = LoadShaderFile("Data\\Shaders\\Effects11\\CopyPS.hlsl");
	if (pixelShaderSource.empty())
		return;

	winrt::com_ptr<ID3DBlob> psBlob;
	errorBlob = nullptr;  // Holds any vertex shader warnings, and put() requires an empty pointer
	hr = D3DCompile(pixelShaderSource.data(), pixelShaderSource.size(), "CopyPS.hlsl", nullptr, nullptr,
		"main", "ps_5_0", 0, 0, psBlob.put(), errorBlob.put());

	if (FAILED(hr)) {
		if (errorBlob) {
			L->error("[EFFECTS11] Failed to compile copy pixel shader: {}", static_cast<char*>(errorBlob->GetBufferPointer()));
		}
		return;
	}

	hr = cs::engine::GetDevice()->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, copyPixelShader.put());
	if (FAILED(hr)) {
		L->error("[EFFECTS11] Failed to create copy pixel shader");
		return;
	}
	cs::render::annotation::SetName(copyPixelShader.get(), "EffectManager::CopyPS");

	D3D11_BUFFER_DESC cbDesc{};
	cbDesc.ByteWidth = 16;
	cbDesc.Usage = D3D11_USAGE_DYNAMIC;
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	cs::engine::GetDevice()->CreateBuffer(&cbDesc, nullptr, ditherConstantBuffer.put());
	cs::render::annotation::SetName(ditherConstantBuffer.get(), "EffectManager::DitherCB");

	// FO4: PadGameBloom draws through CopyTexture with this shader and its edge constants.
	padBloomPixelShader = cs::util::CompilePixelShader("EffectManager::PadBloomPS", L"Data\\Shaders\\FO4\\Effects11\\PadBloom.ps.hlsl");
	cs::engine::GetDevice()->CreateBuffer(&cbDesc, nullptr, padBloomConstantBuffer.put());
	cs::render::annotation::SetName(padBloomConstantBuffer.get(), "EffectManager::PadBloomCB");

	L->info("[EFFECTS11] Created texture copy shaders successfully");
}

void EffectManager::CreateColorCorrectionShader()
{
	auto* device = cs::engine::GetDevice();
	// UAV creation alone does not guarantee that an FP16 vector can be read back in the shader.
	D3D11_FEATURE_DATA_FORMAT_SUPPORT2 support{ DXGI_FORMAT_R16G16B16A16_FLOAT, 0 };
	constexpr UINT required = D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD | D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE;
	if (SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, &support, sizeof(support))) &&
		(support.OutFormatSupport2 & required) == required)
		colorCorrectionComputeShader = cs::util::CompileComputeShader("EffectManager::ColorCorrectionCS", L"Data\\Shaders\\FO4\\Effects11\\ColorCorrection.cs.hlsl");

	// Keep the fallback available if resource creation fails at a later resize.
	colorCorrectionPixelShader = cs::util::CompilePixelShader("EffectManager::ColorCorrectionPS", L"Data\\Shaders\\FO4\\Effects11\\ColorCorrection.ps.hlsl");
	if (!colorCorrectionComputeShader && !colorCorrectionPixelShader)
		return;

	// Create constant buffer
	D3D11_BUFFER_DESC cbDesc = {};
	cbDesc.Usage = D3D11_USAGE_DYNAMIC;
	cbDesc.ByteWidth = sizeof(float) * 4;  // Brightness, gamma, frame count and the dither switch
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

	const HRESULT hr = device->CreateBuffer(&cbDesc, nullptr, colorCorrectionConstantBuffer.put());
	if (FAILED(hr)) {
		L->error("[EFFECTS11] Failed to create color correction constant buffer");
		return;
	}
	cs::render::annotation::SetName(colorCorrectionConstantBuffer.get(), "EffectManager::ColorCorrectionCB");

	L->info("[EFFECTS11] Colour correction uses {}", colorCorrectionComputeShader ? "typed FP16 UAV" : "separate SRV and RTV");
}

void EffectManager::UpdateCommonData()
{
	commonData = {};
	currentWeatherID = previousWeatherID = 0;

	// FO4: weather, game hour and interior state come from the F4CS accessors.
	const auto weather = cs::engine::SnapshotWeather();
	const float gameHour = cs::engine::GetGameHour().value_or(12.0f);
	const GameWeather lastGameWeather = std::exchange(gameWeather, {});
	gameWeather.transition = weather.transitionPct;
	gameWeather.hour = gameHour;

	// Update timer
	{
		// FO4: presets are timed with the wall clock.
		static auto lastTime = std::chrono::steady_clock::now();
		const auto now = std::chrono::steady_clock::now();
		auto delta = std::chrono::duration<float>(now - lastTime).count();
		lastTime = now;

		static double timer = 0.0;
		timer += delta;

		// Wrap in double: as a float, milliseconds lose sub-frame precision after a few hours of play
		auto modifiedTimer = static_cast<float>(std::fmod(timer * 1000.0, 16777216.0) / 16777216.0);

		// Exponential smoothing with a ~0.5s time constant so Timer.y doesn't jitter per frame
		static constexpr float fpsSmoothingRate = 2.0f;
		if (delta > 0.0f)
			averageFps += (1.0f / delta - averageFps) * std::clamp(delta * fpsSmoothingRate, 0.0f, 1.0f);

		commonData.timer[0] = modifiedTimer;
		commonData.timer[1] = averageFps;
		// FO4: Timer.z is the engine's frame number; the chain's own count below only seeds the dither.
		commonData.timer[2] = static_cast<float>(cs::render::GetFrameState().engineFrame % 9999);
		commonData.timer[3] = delta;

		frameCount++;
	}

	// Update weather
	{
		if (weather.current || weather.previous) {
			// FO4: Fallout 4 clears lastWeather once a transition ends, where Skyrim keeps it. One cleared while the transition still runs is
			// taken from the last frame, and a settled weather is its own outgoing weather.
			gameWeather.current = weather.current ? weather.current->GetFormID() : 0;
			gameWeather.previous = weather.previous ? weather.previous->GetFormID() : 0;
			if (!gameWeather.previous && weather.transitionPct < 1.0f && lastGameWeather.valid && !cs::render::GetFrameState().HasReset())
				gameWeather.previous = lastGameWeather.current == gameWeather.current ? lastGameWeather.previous : lastGameWeather.current;
			gameWeather.valid = true;

			auto& weatherManager = WeatherManager::GetSingleton();
			uint32_t currentID = WeatherManager::PresetFormID(gameWeather.current);
			uint32_t lastID = WeatherManager::PresetFormID(gameWeather.previous || weather.transitionPct < 1.0f ? gameWeather.previous : gameWeather.current);

			currentWeatherID = weatherManager.GetEffectiveWeatherID(currentID);
			previousWeatherID = weatherManager.GetEffectiveWeatherID(lastID);
		} else {
			// FO4: a skyless interior has no weather, and its location can still be mapped to one.
			currentWeatherID = previousWeatherID = WeatherManager::GetSingleton().GetEffectiveWeatherID(0);
		}

		// FO4: a cell can be drawn with no weather set, which Skyrim does not expect; the preset still gets the transition, the hour and
		// the interior's lighting template.
		auto& weatherManager = WeatherManager::GetSingleton();
		float transition = weather.transitionPct;
		SelectInteriorTemplates(transition);
		commonData.weather[0] = static_cast<float>(currentWeatherID);
		commonData.weather[1] = static_cast<float>(previousWeatherID);
		commonData.weather[2] = transition;
		commonData.weather[3] = gameHour;

		commonData.enbWeather[0] = static_cast<float>(weatherManager.GetWeatherIndex(currentWeatherID));
		commonData.enbWeather[1] = static_cast<float>(weatherManager.GetWeatherIndex(previousWeatherID));
		commonData.enbWeather[2] = commonData.weather[2];
		commonData.enbWeather[3] = commonData.weather[3];
	}

	// Update time of day
	{
		auto& settingManager = SettingManager::GetSingleton();

		// Clamp current time to valid range
		float currentTime = std::clamp(gameHour, 0.0f, 24.0f);

		// Load time of day settings using cached IDs
		const float nightTime = settingManager.GetValue<float>(ids.nightTime);
		const float sunriseTime = settingManager.GetValue<float>(ids.sunriseTime);
		const float dawnDuration = settingManager.GetValue<float>(ids.dawnDuration);
		const float dayTime = settingManager.GetValue<float>(ids.dayTime);
		const float sunsetTime = settingManager.GetValue<float>(ids.sunsetTime);
		const float duskDuration = settingManager.GetValue<float>(ids.duskDuration);

		commonData.eInteriorFactor = cs::engine::IsInterior();

		// Initialize and set factors
		float factors[static_cast<int>(TimeOfDayFactorIndex::Count)] = { 0.0f };

		{
			// Calculate transition points
			const float dawnStart = sunriseTime - dawnDuration;
			const float dawnMid = sunriseTime - (dawnDuration * 0.5f);
			const float duskMid = sunsetTime + (duskDuration * 0.5f);
			const float duskEnd = sunsetTime + duskDuration;

			// Time points array with 24h wraparound
			const float timePoints[] = {
				nightTime, dawnStart, dawnMid, sunriseTime, dayTime, sunsetTime, duskMid, duskEnd,
				nightTime + 24.0f, dawnStart + 24.0f, dawnMid + 24.0f, sunriseTime + 24.0f,
				dayTime + 24.0f, sunsetTime + 24.0f, duskMid + 24.0f, duskEnd + 24.0f
			};

			// Find current and next time periods
			int currentIdx = 0, nextIdx = 0;
			float currentPeriodTime = 0.0f, nextPeriodTime = 24.0f;

			for (int i = 0; i < 16; i++) {
				const float t = timePoints[i];
				if (currentTime >= t && t >= currentPeriodTime) {
					currentIdx = i;
					currentPeriodTime = t;
				}
				if (t > currentTime && nextPeriodTime >= t) {
					nextIdx = i;
					nextPeriodTime = t;
				}
			}

			// Map time point indices to time of day factors
			constexpr int factorMapping[] = {
				static_cast<int>(TimeOfDayFactorIndex::Night),
				static_cast<int>(TimeOfDayFactorIndex::Night),
				static_cast<int>(TimeOfDayFactorIndex::Dawn),
				static_cast<int>(TimeOfDayFactorIndex::Sunrise),
				static_cast<int>(TimeOfDayFactorIndex::Day),
				static_cast<int>(TimeOfDayFactorIndex::Sunset),
				static_cast<int>(TimeOfDayFactorIndex::Dusk),
				static_cast<int>(TimeOfDayFactorIndex::Night)
			};
			const int currentFactor = factorMapping[currentIdx % 8];
			const int nextFactor = factorMapping[nextIdx % 8];

			// Calculate blend weight
			float timeDiff = std::abs(nextPeriodTime - currentPeriodTime);
			if (timeDiff == 0.0f)
				timeDiff = 1.0f;

			const float blend = std::abs(currentTime - currentPeriodTime) / timeDiff;

			if (currentFactor == nextFactor) {
				factors[currentFactor] = 1.0f;
			} else {
				factors[currentFactor] = std::clamp(1.0f - blend, 0.0f, 1.0f);
				factors[nextFactor] = std::clamp(blend, 0.0f, 1.0f);
			}

			constexpr float dayPowerCurve = 0.6f;
			float powDay = std::pow(factors[static_cast<int>(TimeOfDayFactorIndex::Day)], dayPowerCurve);
			powDay = std::clamp(powDay, 0.0f, 1.0f);

			if (powDay > FLT_MIN) {
				const float complement = 1.0f - powDay;

				// FO4: a preset's DayTime can sit next to dawn, dusk or night instead of sunrise or sunset, so the period
				// blended with day takes the complement, whichever it is, and the weights still add up to one.
				const int other = currentFactor == static_cast<int>(TimeOfDayFactorIndex::Day) ? nextFactor : currentFactor;
				if (other != static_cast<int>(TimeOfDayFactorIndex::Day)) {
					factors[other] = std::clamp(complement, 0.0f, 1.0f);
				}
			}

			factors[static_cast<int>(TimeOfDayFactorIndex::Day)] = powDay;

			// FO4: the FX clock keeps all six periods indoors. Only the Day weight splits interior day and night.
			commonData.enbTimeOfDay1[static_cast<int>(TimeOfDay1Index::Dawn)] = factors[static_cast<int>(TimeOfDayFactorIndex::Dawn)];
			commonData.enbTimeOfDay1[static_cast<int>(TimeOfDay1Index::Sunrise)] = factors[static_cast<int>(TimeOfDayFactorIndex::Sunrise)];
			commonData.enbTimeOfDay1[static_cast<int>(TimeOfDay1Index::Day)] = factors[static_cast<int>(TimeOfDayFactorIndex::Day)];
			commonData.enbTimeOfDay1[static_cast<int>(TimeOfDay1Index::Sunset)] = factors[static_cast<int>(TimeOfDayFactorIndex::Sunset)];
			commonData.enbTimeOfDay2[static_cast<int>(TimeOfDay2Index::Dusk)] = factors[static_cast<int>(TimeOfDayFactorIndex::Dusk)];
			commonData.enbTimeOfDay2[static_cast<int>(TimeOfDay2Index::Night)] = factors[static_cast<int>(TimeOfDayFactorIndex::Night)];
			commonData.enbTimeOfDay2[static_cast<int>(TimeOfDay2Index::InteriorDay)] = commonData.eInteriorFactor * powDay;
			commonData.enbTimeOfDay2[static_cast<int>(TimeOfDay2Index::InteriorNight)] = commonData.eInteriorFactor * (1.0f - powDay);
			commonData.enbNightDayFactor = commonData.eInteriorFactor ? 1.0f : 1.0f - factors[static_cast<int>(TimeOfDayFactorIndex::Night)];

			// FO4: keep Skyrim's mutually exclusive weights for the settings, world and editor.
			if (!commonData.eInteriorFactor) {
				std::ranges::copy(commonData.enbTimeOfDay1, commonData.timeOfDay1);
				std::ranges::copy(commonData.enbTimeOfDay2, commonData.timeOfDay2);
			}
		}

		// Calculate distance to night time (handling 24h wraparound)
		float distToNight = std::abs(currentTime - nightTime);
		if (distToNight > 12.0f) {
			distToNight = 24.0f - distToNight;
		}

		// Calculate distance to day time (handling 24h wraparound)
		float distToDay = std::abs(currentTime - dayTime);
		if (distToDay > 12.0f) {
			distToDay = 24.0f - distToDay;
		}

		// Night/day factor: 0.0 = pure night, 1.0 = pure day
		// Based on relative proximity to day vs night times
		if (distToNight + distToDay > 0.0f) {
			commonData.eNightDayFactor = distToNight / (distToNight + distToDay);
		} else {
			commonData.eNightDayFactor = 0.5f;  // Fallback if both distances are 0
		}

		commonData.timeOfDay2[static_cast<int>(TimeOfDay2Index::InteriorDay)] = commonData.eInteriorFactor * commonData.eNightDayFactor;
		commonData.timeOfDay2[static_cast<int>(TimeOfDay2Index::InteriorNight)] = commonData.eInteriorFactor * (1.0f - commonData.eNightDayFactor);
	}

	// FO4: CommonLibF4 exposes worldFOV directly.
	if (auto camera = RE::PlayerCamera::GetSingleton())
		commonData.fieldOfView = camera->worldFOV;

	UpdateCursorData();
	UpdateLightParameters();
}

// FO4: a skyless interior has no weather of its own, so the cell's lighting template, and on 1.11.240 the room's, selects the weather
// group unless the location is mapped explicitly. Each end of a room transition may fall back to the cell's
// template, and that blend is not carried into a weather transition.
void EffectManager::SelectInteriorTemplates(float& a_transition)
{
	auto& weatherManager = WeatherManager::GetSingleton();
	if (!cs::engine::IsInterior() || !cs::engine::IsSkylessInterior() || !SettingManager::GetSingleton().GetValue<bool>(ids.enableMultipleWeathers) ||
		weatherManager.GetWeatherEntries().empty() || weatherManager.GetEffectiveWeatherID(0) != 0)
		return;

	auto* player = RE::PlayerCharacter::GetSingleton();
	const auto* cell = player ? player->GetParentCell() : nullptr;
	if (!cell || !cell->IsInterior())
		return;

	if (cell->lightingTemplate)
		gameWeather.lightingTemplate = cell->lightingTemplate->GetFormID();

	uint32_t previousTemplate = 0;
	float roomTransition = 1.0f;
	if (REX::FModule::GetExecutingModule().GetFileVersion() == F4SE::RUNTIME_1_11_240) {
		if (const auto* sky = RE::Sky::GetSingleton()) {
			gameWeather.roomTemplate = RoomTemplate(sky->currentRoom, cell);
			if (sky->previousRoom && sky->previousRoom != sky->currentRoom && sky->lightingTransitionTimer > 0) {
				previousTemplate = RoomTemplate(sky->previousRoom, cell);
				roomTransition = std::clamp(sky->lightingTransition, 0.0f, 1.0f);
			}
		}
	}

	const auto listed = [&](uint32_t a_id) {
		a_id = WeatherManager::PresetFormID(a_id);
		return weatherManager.FindWeatherEntry(a_id) ? a_id : 0u;
	};
	const uint32_t cellTemplate = listed(gameWeather.lightingTemplate);
	const auto resolve = [&](uint32_t a_id) {
		const uint32_t room = listed(a_id);
		return room ? room : cellTemplate;
	};
	const uint32_t target = resolve(gameWeather.roomTemplate);
	const uint32_t source = roomTransition < 1.0f ? resolve(previousTemplate) : target;
	if (target || source) {
		currentWeatherID = target;
		previousWeatherID = source;
		a_transition = target == source ? 1.0f : roomTransition;
	}
}

void EffectManager::UpdateCursorData()
{
	commonData.tempInfo1[0] = cursorPosition[0];
	commonData.tempInfo1[1] = cursorPosition[1];

	// Shaders get the cursor while a UI that shows it is open, e.g. for click-to-focus depth of field
	// FO4: DearModdingUI reports the pointer while its Effects11 cursor overlay has focus, with widget-owned presses already excluded.
	DMUI_PointerState io;
	{
		std::scoped_lock lock(pointerMutex);
		io = pointer;
		pointer.pressed = 0;
	}
	if (io.active) {
		if (io.viewport.x > 0.0f && io.viewport.y > 0.0f) {
			cursorPosition[0] = std::clamp(io.position.x / io.viewport.x, 0.0f, 1.0f);
			cursorPosition[1] = std::clamp(io.position.y / io.viewport.y, 0.0f, 1.0f);
			commonData.tempInfo1[0] = cursorPosition[0];
			commonData.tempInfo1[1] = cursorPosition[1];
			commonData.tempInfo1[2] = 1.0f;

			commonData.tempInfo1[3] = static_cast<float>(io.down & 7);
			if (io.pressed & 1) {
				lastLeftClick[0] = cursorPosition[0];
				lastLeftClick[1] = cursorPosition[1];
			}
			if (io.pressed & 2) {
				lastRightClick[0] = cursorPosition[0];
				lastRightClick[1] = cursorPosition[1];
			}
		}
	}

	commonData.tempInfo2[0] = lastLeftClick[0];
	commonData.tempInfo2[1] = lastLeftClick[1];
	commonData.tempInfo2[2] = lastRightClick[0];
	commonData.tempInfo2[3] = lastRightClick[1];
}

void EffectManager::UpdateLightParameters()
{
	// FO4: sun direction, visibility and the camera come from the F4CS accessors.
	float3 sunDirection;
	if (cs::engine::IsInterior() || cs::engine::IsSkyHidden() || !cs::engine::TryGetSunDiscDirectionWS(sunDirection.x, sunDirection.y, sunDirection.z))
		return;

	const float visibility = cs::engine::SunDiscVisibility();
	if (visibility <= 0.0f)
		return;

	const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
	if (!camera)
		return;

	// FO4: the captured record keeps the game's untransposed row-vector matrix.
	const auto clip = DirectX::XMVector4Transform(DirectX::XMVectorSet(sunDirection.x, sunDirection.y, sunDirection.z, 0.0f), DirectX::XMLoadFloat4x4(&camera->ViewProjectionUnjittered));
	const float clipW = DirectX::XMVectorGetW(clip);
	if (clipW <= 0.0f)
		return;

	commonData.lightParameters[0] = DirectX::XMVectorGetX(clip) / clipW;
	commonData.lightParameters[1] = DirectX::XMVectorGetY(clip) / clipW;
	commonData.lightParameters[3] = visibility;
}

bool EffectManager::UsesGameInput(const EffectBase& a_effect) const
{
	// FO4: these stages read the game's textures even if the preset supplies its own files.
	return (&a_effect == &enbBloom && SettingManager::GetSingleton().GetValue<bool>(ids.useOriginalBloom)) ||
	       (&a_effect == &enbAdaptation && SettingManager::GetSingleton().GetValue<bool>(ids.useOriginalAdaptation));
}

bool EffectManager::StageRequested(const EffectBase& a_effect, uint32_t enableSettingID) const
{
	if (&a_effect == &enbLens && enbLens.IsDisabled())
		return false;
	return !UsesGameInput(a_effect) && (enableSettingID == 0xFFFFFFFF || SettingManager::GetSingleton().GetValue<bool>(enableSettingID));
}

bool EffectManager::WillEffectRun(EffectBase& a_effect, uint32_t enableSettingID)
{
	return a_effect.IsCompiled() && StageRequested(a_effect, enableSettingID);
}

EffectManager::StageList EffectManager::Stages()
{
	return { { { &enbEffectPrePass, ids.usePrePass }, { &enbDepthOfField, ids.useDepthOfField }, { &enbBloom, ids.useBloom }, { &enbLens, ids.useLens },
		{ &enbAdaptation, ids.useAdaptation }, { &enbEffect, 0xFFFFFFFF }, { &enbEffectPostPass, ids.usePostPass } } };
}

// Loading, live validation and depth selection must agree on enabled techniques.
template <class Predicate>
bool EffectManager::AnyActiveTechnique(EffectBase* effect, Predicate&& check)
{
	const auto sequence = [&](const std::string& a_name) {
		const auto it = effect->techniques.find(a_name);
		if (it == effect->techniques.end())
			return false;
		bool previous = false;
		for (auto& info : it->second) {
			if (!info.technique || !effect->IsTechniqueEnabled(info))
				continue;
			if (check(info.technique.get(), previous))
				return true;
			previous |= info.passCount != 0;
		}
		return false;
	};
	const auto helper = [&](const char* a_name) {
		auto* technique = effect->GetEnabledHelper(a_name);
		return technique && check(technique, false);
	};
	if (effect == &enbDepthOfField)
		return helper("Aperture") || helper("ReadFocus") || helper("Focus") || sequence(enbDepthOfField.GetImageTechnique());
	if (effect == &enbAdaptation)
		return helper("Downsample") || helper("Draw");
	return sequence(effect == &enbEffect ? enbEffect.GetImageTechnique() : effect->GetSelectedTechnique());
}

std::string EffectManager::ActiveStageError()
{
	for (const auto& [effect, setting] : Stages()) {
		if (!effect->IsCompiled()) {
			if (effect->IsRequired() || (effect->IsFilePresent() && StageRequested(*effect, setting))) {
				const auto& errors = effect->GetErrors();
				return effect->GetName() + ": " + (errors.empty() ? "could not load the effect" : errors.back());
			}
		} else if (effect->HasPassChecks() && StageRequested(*effect, setting)) {
			const char* error = nullptr;
			if (AnyActiveTechnique(effect, [&](auto* technique, bool previous) {
					error = effect->PassError(technique, previous);
					return error != nullptr;
				}))
				return error;
		}
	}
	return {};
}

// FO4: Skyrim always has its depth; Fallout 4's canonical depth is a copy that can be missing, so the chain says whether it reads one.
bool EffectManager::NeedsDepth()
{
	for (const auto& [effect, enableSettingID] : Stages()) {
		if (!WillEffectRun(*effect, enableSettingID) || !effect->GetEffect() || effect->HasCustomTexture("TextureDepth"))
			continue;

		auto& reads = depthReads[effect];
		if (reads.effect.get() != effect->GetEffect()) {
			reads.effect.copy_from(effect->GetEffect());
			reads.techniques.clear();
		}

		const auto technique = [&](ID3DX11EffectTechnique* a_technique, bool) {
			if (!a_technique || !a_technique->IsValid())
				return false;
			const auto [it, added] = reads.techniques.try_emplace(a_technique, false);
			if (added)
				it->second = TechniqueReadsDepth(a_technique);
			return it->second;
		};
		if (AnyActiveTechnique(effect, technique))
			return true;
	}
	return false;
}

bool EffectManager::NeedsCamera()
{
	return std::ranges::any_of(Stages(), [&](const auto& a_stage) { return WillEffectRun(*a_stage.first, a_stage.second) && !a_stage.first->externBindings.empty(); });
}

// FO4: with a scaled render the game's bloom fills only part of its texture, and a clamp sampler stops at the allocation edge, not the
// scaled viewport; the last active texels are extended in a private copy and the game's UV scale is kept.
ID3D11ShaderResourceView* EffectManager::PadGameBloom(ID3D11ShaderResourceView* a_bloom)
{
	const auto resolution = cs::render::GetRenderResolution();
	if (resolution.widthRatio >= 1.0f && resolution.heightRatio >= 1.0f)
		return a_bloom;

	D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc{};
	a_bloom->GetDesc(&viewDesc);
	winrt::com_ptr<ID3D11Resource> resource;
	a_bloom->GetResource(resource.put());
	const auto texture = resource.try_as<ID3D11Texture2D>();
	if (!texture)
		return nullptr;

	D3D11_TEXTURE2D_DESC desc{};
	texture->GetDesc(&desc);
	const uint32_t width = std::max(1u, desc.Width >> viewDesc.Texture2D.MostDetailedMip);
	const uint32_t height = std::max(1u, desc.Height >> viewDesc.Texture2D.MostDetailedMip);
	const uint32_t x = cs::render::ScaledExtent(width, resolution.widthRatio);
	const uint32_t y = cs::render::ScaledExtent(height, resolution.heightRatio);
	if (x == width && y == height)
		return a_bloom;
	if (!x || !y || !padBloomPixelShader || !padBloomConstantBuffer)
		return nullptr;

	if (texturePaddedBloom.texture) {
		D3D11_TEXTURE2D_DESC paddedDesc{};
		texturePaddedBloom.texture->GetDesc(&paddedDesc);
		if (paddedDesc.Width != width || paddedDesc.Height != height)
			texturePaddedBloom = {};
	}
	if (!texturePaddedBloom.texture)
		texturePaddedBloom = TextureManager::CreateTexture(width, height, DXGI_FORMAT_R16G16B16A16_FLOAT, "EffectManager::GameBloom");

	auto context = cs::engine::GetImmediateContext();

	D3D11_MAPPED_SUBRESOURCE mapped;
	DX::ThrowIfFailed(context->Map(padBloomConstantBuffer.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
	*static_cast<float4*>(mapped.pData) = { static_cast<float>(x - 1), static_cast<float>(y - 1), 0.0f, 0.0f };
	context->Unmap(padBloomConstantBuffer.get(), 0);
	ID3D11Buffer* cbs[] = { padBloomConstantBuffer.get() };
	context->PSSetConstantBuffers(1, 1, cbs);

	if (!CopyTexture(a_bloom, texturePaddedBloom.rtv.get(), false, padBloomPixelShader.get()))
		return nullptr;

	ID3D11RenderTargetView* nullRTV = nullptr;
	context->OMSetRenderTargets(1, &nullRTV, nullptr);
	return texturePaddedBloom.srv.get();
}

// FO4: Skyrim's histories only start again when an effect is applied; here they also start after a resize, a game
// reset and a skipped frame, clearing the side targets, which can hold history such as lens droplets.
void EffectManager::ResetHistory(EffectBase* a_stage)
{
	auto context = cs::engine::GetImmediateContext();
	auto& textureManager = TextureManager::GetSingleton();

	static constexpr float clearColor[4] = {};
	const auto clear = [&](const std::string& name) {
		if (auto* texture = textureManager.FindCommonTexture(name); texture && texture->rtv)
			context->ClearRenderTargetView(texture->rtv.get(), clearColor);
	};
	if (a_stage) {
		for (const auto& [name, sequence] : a_stage->techniques)
			for (const auto& pass : sequence)
				if (!pass.renderTargetName.empty())
					clear(pass.renderTargetName);
	} else {
		for (const auto& target : RenderTargets)
			clear(target);
	}

	if (!a_stage || a_stage == &enbAdaptation)
		enbAdaptation.ResetHistory();
	if (!a_stage || a_stage == &enbDepthOfField)
		enbDepthOfField.ResetHistory();
}

void EffectManager::UpdateCommonVariablesForEffect(Effect& effect)
{
	if (!effect.GetEffect())
		return;

	// FO4: the canonical cinematic depth stands where Skyrim read the main depth-stencil.
	effect.SetShaderResourceVariable("TextureDepth", textureDepth);

	auto& textureManager = TextureManager::GetSingleton();
	for (const auto& targetName : RenderTargets) {
		if (auto* texture = textureManager.FindCommonTexture(targetName))
			effect.SetShaderResourceVariable(targetName, texture->srv.get());
	}

	effect.SetVectorVariable("Timer", commonData.timer, sizeof(commonData.timer));
	effect.SetVectorVariable("Weather", commonData.enbWeather, sizeof(commonData.enbWeather));
	effect.SetVectorVariable("WeatherAndTime", commonData.enbWeather, sizeof(commonData.enbWeather));
	effect.SetVectorVariable("TimeOfDay1", commonData.enbTimeOfDay1, sizeof(commonData.enbTimeOfDay1));
	effect.SetVectorVariable("TimeOfDay2", commonData.enbTimeOfDay2, sizeof(commonData.enbTimeOfDay2));
	effect.SetVectorVariable("ENightDayFactor", &commonData.enbNightDayFactor, sizeof(commonData.enbNightDayFactor));
	effect.SetVectorVariable("EInteriorFactor", &commonData.eInteriorFactor, sizeof(commonData.eInteriorFactor));
	effect.SetVectorVariable("FieldOfView", &commonData.fieldOfView, sizeof(commonData.fieldOfView));
	effect.SetVectorVariable("tempInfo1", commonData.tempInfo1, sizeof(commonData.tempInfo1));
	effect.SetVectorVariable("tempInfo2", commonData.tempInfo2, sizeof(commonData.tempInfo2));
	effect.SetVectorVariable("LightParameters", commonData.lightParameters, sizeof(commonData.lightParameters));

	static constexpr float adaptiveQuality = 0.0f;
	effect.SetVectorVariable("AdaptiveQuality", &adaptiveQuality, sizeof(adaptiveQuality));

	static constexpr float tempF[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	effect.SetVectorVariable("tempF1", tempF, sizeof(tempF));
	effect.SetVectorVariable("tempF2", tempF, sizeof(tempF));
	effect.SetVectorVariable("tempF3", tempF, sizeof(tempF));

	static constexpr float bloomSize[4] = { 1024.0f, 1.0f / 1024.0f, 1.0f, 1.0f };
	effect.SetVectorVariable("BloomSize", bloomSize, sizeof(bloomSize));

	if (&effect != &enbDepthOfField)
		effect.SetShaderResourceVariable("TextureAperture", enbDepthOfField.GetApertureSRV());

	// FO4: every stage gets the bloom, lens and adaptation results that exist when it runs, where Skyrim binds them for enbeffect.fx and
	// depth of field alone, because Fallout 4 prepass and postpass files sample them.
	const auto stages = Stages();
	const auto position = [&](const Effect* a_stage) {
		return std::ranges::find(stages, a_stage, [](const auto& a_entry) { return static_cast<const Effect*>(a_entry.first); }) - stages.begin();
	};
	const auto result = [&](auto& a_stage, uint32_t a_setting, const char* a_texture) -> ID3D11ShaderResourceView* {
		const bool available = position(&effect) > position(&a_stage) && WillEffectRun(a_stage, a_setting) && a_stage.HasOutput();
		auto* texture = available ? textureManager.FindCommonTexture(a_texture) : nullptr;
		return texture ? texture->srv.get() : nullptr;
	};
	effect.SetShaderResourceVariable("TextureBloom", textureGameBloom ? textureGameBloom : result(enbBloom, ids.useBloom, "TextureBloom"));
	effect.SetShaderResourceVariable("TextureLens", result(enbLens, ids.useLens, "TextureLens"));
	auto* adaptation = WillEffectRun(enbAdaptation, ids.useAdaptation) ? enbAdaptation.GetOutputSRV() : nullptr;
	effect.SetShaderResourceVariable("TextureAdaptation", textureGameAdaptation ? textureGameAdaptation : adaptation);
}

bool EffectManager::CopyToTarget(ID3D11Texture2D* a_source, ID3D11ShaderResourceView* a_sourceSRV, ID3D11Texture2D* a_dest, ID3D11RenderTargetView* a_destRTV)
{
	auto context = cs::engine::GetImmediateContext();

	const bool distinct = a_source && a_dest && a_source != a_dest;
	D3D11_TEXTURE2D_DESC srcDesc{}, dstDesc{};
	if (distinct) {
		a_source->GetDesc(&srcDesc);
		a_dest->GetDesc(&dstDesc);
	}
	const bool layoutsMatch = srcDesc.Format == dstDesc.Format && srcDesc.Width == dstDesc.Width && srcDesc.Height == dstDesc.Height &&
	                          srcDesc.MipLevels == dstDesc.MipLevels && srcDesc.ArraySize == dstDesc.ArraySize &&
	                          srcDesc.SampleDesc.Count == dstDesc.SampleDesc.Count && srcDesc.SampleDesc.Quality == dstDesc.SampleDesc.Quality;
	bool copied = true;
	if (distinct && layoutsMatch)
		context->CopyResource(a_dest, a_source);
	else
		copied = CopyTexture(a_sourceSRV, a_destRTV, false);

	context->OMSetRenderTargets(0, nullptr, nullptr);
	return copied;
}

bool EffectManager::CopyTexture(ID3D11ShaderResourceView* a_source, ID3D11RenderTargetView* a_dest, bool a_dither,
	ID3D11PixelShader* a_pixelShader, ID3D11Buffer* a_constants)
{
	if (!a_source || !a_dest || !copyPixelShader || !copyVertexShader || (!a_constants && !ditherConstantBuffer)) {
		static Util::OnceFlag logged;
		if (logged.First())
			L->warn("[EFFECTS11] Invalid parameters or shaders not initialized for texture copy");
		return false;
	}

	auto context = cs::engine::GetImmediateContext();

	// Set viewport based on destination render target
	winrt::com_ptr<ID3D11Resource> resource;
	a_dest->GetResource(resource.put());
	winrt::com_ptr<ID3D11Texture2D> texture;
	if (!resource || !resource.try_as(texture) || !texture) {
		L->error("[EFFECTS11] Failed to get Texture2D from destination render target");
		return false;
	}
	D3D11_TEXTURE2D_DESC texDesc;
	texture->GetDesc(&texDesc);

	D3D11_VIEWPORT viewport = {};
	viewport.TopLeftX = 0.0f;
	viewport.TopLeftY = 0.0f;
	viewport.Width = static_cast<float>(texDesc.Width);
	viewport.Height = static_cast<float>(texDesc.Height);
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;
	context->RSSetViewports(1, &viewport);

	// Set up for copy operation
	context->OMSetRenderTargets(1, &a_dest, nullptr);
	context->OMSetDepthStencilState(nullptr, 0);
	context->RSSetState(rasterizerState.get());
	context->OMSetBlendState(blendState.get(), nullptr, 0xFFFFFFFF);

	// Set IA state
	UINT stride = 20;  // 3 floats position + 2 floats texcoord
	UINT offset = 0;
	ID3D11Buffer* vbs[] = { quadVertexBuffer.get() };
	context->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
	context->IASetInputLayout(inputLayout.get());
	context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

	// Set shaders
	context->VSSetShader(copyVertexShader.get(), nullptr, 0);
	context->PSSetShader(a_pixelShader ? a_pixelShader : copyPixelShader.get(), nullptr, 0);

	if (a_constants) {
		context->PSSetConstantBuffers(0, 1, &a_constants);
	} else {
		const float ditherAmplitude = a_dither ? 1.0f / 255.0f : 0.0f;

		D3D11_MAPPED_SUBRESOURCE mapped;
		if (FAILED(context->Map(ditherConstantBuffer.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
			return false;
		struct DitherCB
		{
			uint32_t frameCount;
			float amplitude;
			uint32_t pad[2];
		};
		*static_cast<DitherCB*>(mapped.pData) = { frameCount, ditherAmplitude, { 0, 0 } };
		context->Unmap(ditherConstantBuffer.get(), 0);
		ID3D11Buffer* cbs[] = { ditherConstantBuffer.get() };
		context->PSSetConstantBuffers(0, 1, cbs);
	}

	// Set source texture
	context->PSSetShaderResources(0, 1, &a_source);

	// Draw fullscreen quad
	context->Draw(4, 0);

	// Clean up SRV binding
	ID3D11ShaderResourceView* nullSRV = nullptr;
	context->PSSetShaderResources(0, 1, &nullSRV);
	return true;
}

bool EffectManager::ApplyColorCorrection(ID3D11ShaderResourceView* a_input, bool a_unsignedScene)
{
	if (!a_input || !colorCorrectionConstantBuffer)
		return false;

	const bool compute = colorCorrectionComputeShader && (!a_unsignedScene || !colorCorrectionPixelShader);
	if (compute ? !textureOriginalUAV : !colorCorrectionPixelShader)
		return false;

	auto& settingManager = SettingManager::GetSingleton();

	auto brightness = settingManager.GetValue<float>(ids.brightness);
	auto gammaCurve = settingManager.GetValue<float>(ids.gammaCurve);

	auto context = cs::engine::GetImmediateContext();

	// Update constant buffer with current settings
	D3D11_MAPPED_SUBRESOURCE mapped;
	HRESULT hr = context->Map(colorCorrectionConstantBuffer.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
	if (FAILED(hr)) {
		L->warn("[EFFECTS11] Failed to map color correction constant buffer");
		return false;
	}
	{
		struct ColorCorrectionCB
		{
			float brightness;
			float gammaCurve;
			uint32_t frameCount;
			uint32_t skipDither;
		};
		auto* cbData = static_cast<ColorCorrectionCB*>(mapped.pData);
		cbData->brightness = brightness;
		cbData->gammaCurve = gammaCurve;
		cbData->frameCount = frameCount;
		cbData->skipDither = a_unsignedScene ? 1u : 0u;
		context->Unmap(colorCorrectionConstantBuffer.get(), 0);
	}

	ID3D11Buffer* constants = colorCorrectionConstantBuffer.get();
	ID3D11Buffer* nullCB = nullptr;
	if (!compute) {
		const bool drawn = CopyTexture(a_input, textureOriginal.rtv.get(), false, colorCorrectionPixelShader.get(), constants);
		context->PSSetConstantBuffers(0, 1, &nullCB);
		context->OMSetRenderTargets(0, nullptr, nullptr);
		return drawn;
	}

	D3D11_TEXTURE2D_DESC texDesc{};
	textureOriginal.texture->GetDesc(&texDesc);
	auto* textureUAV = textureOriginalUAV.get();
	context->CSSetShader(colorCorrectionComputeShader.get(), nullptr, 0);
	context->CSSetConstantBuffers(0, 1, &constants);
	context->CSSetUnorderedAccessViews(0, 1, &textureUAV, nullptr);
	context->Dispatch((texDesc.Width + 7) / 8, (texDesc.Height + 7) / 8, 1);

	ID3D11UnorderedAccessView* nullUAV = nullptr;
	context->CSSetShader(nullptr, nullptr, 0);
	context->CSSetConstantBuffers(0, 1, &nullCB);
	context->CSSetUnorderedAccessViews(0, 1, &nullUAV, nullptr);
	return true;
}

void EffectManager::SetPointer(const DMUI_PointerState& a_pointer)
{
	std::scoped_lock lock(pointerMutex);
	const auto pressed = pointer.pressed;
	pointer = a_pointer;
	pointer.pressed |= pressed;
}
