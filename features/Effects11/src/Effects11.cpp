#include "Effects11.h"

#include "ENBHelper.h"
#include "Editor/Effects11Editor.h"
#include "EffectManager.h"
#include "PresetManager.h"
#include "SettingManager.h"
#include "WorldSettings.h"

#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/CinematicPass.h"
#include "Render/Engine.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjection.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "World/Sky.h"
#include "World/SkyHooks.h"

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");

	cs::AutoRegister<Effects11> autoRegister;

	std::string StoredPresetId(const std::string& a_stored)
	{
		return a_stored == cs::features::effects::kLegacyPreset ? std::string(PresetManager::kLegacyPresetId) : a_stored;
	}

	float GetMainTargetRadianceLimit()
	{
		auto* rtv = cs::engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kMain);
		if (!rtv)
			return 1.0f;

		D3D11_RENDER_TARGET_VIEW_DESC desc{};
		rtv->GetDesc(&desc);
		switch (desc.Format) {
		case DXGI_FORMAT_R16G16B16A16_FLOAT:
		case DXGI_FORMAT_R32G32B32A32_FLOAT:
		case DXGI_FORMAT_R11G11B10_FLOAT:
			return 4096.0f;
		default:
			return 1.0f;
		}
	}
}

Effects11* Effects11::GetSingleton()
{
	static Effects11 instance;
	return &instance;
}

// FO4: DMUI hands the pointer to the host client, which passes it on through this entry of the settings header.
void cs::features::effects::SetPointer(const DMUI_PointerState& a_pointer)
{
	EffectManager::GetSingleton().SetPointer(a_pointer);
}

void Effects11::DrawSettings()
{
	Effects11Editor::GetSingleton().DrawLauncher();
}

void Effects11::ToggleEnabled()
{
	// FO4: Skyrim switches PostProcessingMode here; F4CS has no such mode, so the toggle turns the preset's UseEffect around until it is
	// pressed again or UseEffect itself changes. The preset's own value stays as it is, so nothing is saved.
	const auto preset = SettingManager::GetSingleton().GetValue<bool>("UseEffect", "GLOBAL");
	toggledUseEffect = toggledUseEffect == static_cast<int>(preset) ? -1 : static_cast<int>(preset);
}

std::optional<std::string> Effects11::GetStoredPreset()
{
	const auto& preset = live.Draft().preset;
	if (preset.empty())
		return std::nullopt;
	return StoredPresetId(preset);
}

void Effects11::StorePreset(const std::optional<std::string>& a_id)
{
	live.Draft().preset = !a_id ? std::string() : (a_id->empty() ? std::string(cs::features::effects::kLegacyPreset) : *a_id);
	live.editCompleted = true;
}

bool Effects11::IsUseEffectEnabled() const
{
	return IsLoaded() && SettingManager::GetSingleton().GetValue<bool>("UseEffect", "GLOBAL") != IsToggled();
}

bool Effects11::IsToggled() const
{
	return toggledUseEffect == static_cast<int>(SettingManager::GetSingleton().GetValue<bool>("UseEffect", "GLOBAL"));
}

bool Effects11::IsPresetEnabled() const
{
	auto& manager = EffectManager::GetSingleton();
	return IsUseEffectEnabled() && manager.IsInitialized() && manager.IsPresetLoaded();
}

void Effects11::Load()
{
	// FO4: in a skyless cell the game leaves uncovered pixels of both composites untouched, so the last preset frame would feed the next one.
	if (!cs::engine::RegisterPreDeferredComposite(*this, [this] { ClearInteriorBackground(); }, cs::engine::HookPriority::Early))
		L->warn("Could not clear the skyless interior background before deferred lighting.");
	// Between Sky Sync's moonlight rebuild and its dim: a color filter lifts zero, so the dim comes last.
	if (!cs::engine::RegisterPostSkyUpdateColors(*this, [](RE::Sky* a_sky) { GetSingleton()->OnSkyUpdateColors(a_sky); }))
		L->warn("Could not follow the sky color update.");
}

void Effects11::OnD3D11Ready(IDXGIAdapter*, ID3D11Device*)
{
	// FO4: F4CS has no preset packs, so the feature's own setting names the preset; without one the default stays.
	auto& presetManager = PresetManager::GetSingleton();
	presetManager.DiscoverPresets();
	selectedPreset = live.Get().preset;
	if (!selectedPreset.empty())
		presetManager.SetActivePreset(StoredPresetId(selectedPreset));
	EffectManager::GetSingleton().Initialize();

	// FO4: the game keeps drawing the cinematic pass; these shaders replace ISHDR on that draw and read the chain's result.
	const char* runtime = REX::FModule::IsRuntimeOG() ? "OG" : (REX::FModule::IsRuntimeAE() ? "AE" : "NG");
	const auto normal = cs::util::CompilePixelShader("Effects11/Cinematic", L"Data\\Shaders\\FO4\\Effects11\\Tonemap.ps.hlsl", { { runtime, "1" } });
	const auto fade = cs::util::CompilePixelShader("Effects11/CinematicFade", L"Data\\Shaders\\FO4\\Effects11\\Tonemap.ps.hlsl", { { runtime, "1" }, { "FADE", "1" } });
	// FO4: Fallout 4 applies the image space's LUT in the gamma pass after the cinematic draw; a preset without UseOriginalColorFilter gets that pass without the LUT.
	const auto gamma = cs::util::CompilePixelShader("Effects11/Gamma", L"Data\\Shaders\\FO4\\Effects11\\Tonemap.ps.hlsl", { { runtime, "1" }, { "FO4_UNFILTERED_GAMMA", "1" } });
	// FO4: the game's four depth-of-field composites are counted as they are bypassed.
	static constexpr auto bindDof = [](size_t a_index) noexcept {
		auto* self = GetSingleton();
		++self->blurPasses[a_index];
		if (++self->focusDraws == 1)
			L->info("Bypassing the native depth-of-field composite blur.");
	};
	if (!cs::engine::RegisterCinematicTonemap(
			*this, cs::engine::TonemapMode::kEffects11, normal.get(), fade.get(),
			[](ID3D11DeviceContext* a_context) noexcept { GetSingleton()->RenderTonemap(a_context); },
			[]() noexcept { return GetSingleton()->tonemapWanted.load(std::memory_order_acquire) && !cs::render::GetFrameState().mainOrLoading; },
			{ .gamma = gamma.get(),
				// FO4: the game's grade is bypassed only on a frame that got a preset image, and never with the Pip-Boy open.
				.skipLut = []() noexcept { return GetSingleton()->unfilteredFrame.load(std::memory_order_acquire) == cs::render::GetFrameState().engineFrame && !cs::render::IsAnyMenuOpen({ cs::render::TrackedMenu::kPipboy }); },
				.bindGamma = [](ID3D11DeviceContext*) noexcept {
					if (++GetSingleton()->gammaDraws == 1)
						L->info("Bypassing the Fallout 4 image-space LUT for the preset.");
				},
				// FO4: a preset with DisableGameDepthOfField drops the game's blur on a frame that got a preset image.
				.skipDof = []() noexcept { return cs::engine::CanOverrideGameDof(GetSingleton()->focusFrame.load(std::memory_order_acquire)); },
				.bindDof = [](ID3D11DeviceContext*) noexcept { bindDof(0); },
				.bindDofFog = [](ID3D11DeviceContext*) noexcept { bindDof(1); },
				.bindBokeh = [](ID3D11DeviceContext*) noexcept { bindDof(2); },
				.bindBokehFog = [](ID3D11DeviceContext*) noexcept { bindDof(3); } }))
		throw std::runtime_error("Could not register the cinematic and gamma shaders.");

	resourcesReady = true;
	SyncPresetActive();
}

void Effects11::Prepass()
{
	if (!resourcesReady)
		return;
	renderThread.store(::GetCurrentThreadId(), std::memory_order_relaxed);

	// FO4: the selected preset is a live F4CS setting, so a change is applied here on the render thread.
	if (const auto& preset = live.Get().preset; preset != selectedPreset) {
		selectedPreset = preset;
		// FO4: WriteSharedData ran before this, so the frame's values are resolved again for the new preset.
		checkedFrame = UINT32_MAX;
		auto& presetManager = PresetManager::GetSingleton();
		// FO4: an emptied setting returns at once to the selection a fresh start makes.
		if (!presetManager.SwitchPreset(selectedPreset.empty() ? presetManager.GetDefaultPresetId() : StoredPresetId(selectedPreset))) {
			// FO4: a refused preset would be the one the next launch starts with, so the setting goes back to the preset that runs.
			cs::render::PostToFrame([this, id = presetManager.GetActivePresetId()] {
				toml::table values;
				values.insert_or_assign("preset", id.empty() ? std::string(cs::features::effects::kLegacyPreset) : id);
				std::string error;
				if (!cs::FeatureManager::Get().CommitLiveSettings(*this, values, cs::settings::Scope::kAll, cs::settings::Persist::kNow, "Effects11::Prepass", error))
					L->warn("Could not store the preset that is running: {}", error);
			});
		}
	}

	SyncPresetActive();

	// FO4: the framework may ask for ownership from any thread, so the answer is taken here once per frame.
	tonemapWanted.store(WantsTonemapOwnership(), std::memory_order_release);
}

void Effects11::WriteSharedData(cs::render::SharedFeatureDataCB& a_feature, cs::render::FO4SharedDataCB&)
{
	// FO4: an error here would leave every feature without its shared data, so it only turns this feature off.
	cs::FeatureManager::Get().RunRuntimeCallback(*this, "WriteSharedData", [&] {
		CheckCommonData();
		a_feature.enbSettings = WorldSettings::Get()->perFrame;
	});
}

void Effects11::SyncPresetActive()
{
	// FO4: no game shader compiles against the preset state and the framework arbitrates tonemap owners, so it changes at once.
	if (toggledUseEffect == static_cast<int>(!SettingManager::GetSingleton().GetValue<bool>("UseEffect", "GLOBAL")))
		toggledUseEffect = -1;
	presetActive = IsPresetEnabled();
	// CheckCommonData only clears this when a hook calls it, which may not happen outside the world.
	if (!presetActive)
		enableEffect = false;
}

void Effects11::CollectTelemetry(cs::telemetry::Sink& a_sink) const
{
	// FO4: the in-game test harness reads these field names.
	a_sink.Field("dof_bypass_draws", focusDraws.load(std::memory_order_relaxed))
		.Field("depth", blurPasses[0].load(std::memory_order_relaxed))
		.Field("depth_fog", blurPasses[1].load(std::memory_order_relaxed))
		.Field("bokeh", blurPasses[2].load(std::memory_order_relaxed))
		.Field("bokeh_fog", blurPasses[3].load(std::memory_order_relaxed));
	a_sink.Field("handover_clears", handoverClears.load(std::memory_order_relaxed));
	a_sink.Field("lighting_template", lightingTemplate.load(std::memory_order_relaxed)).Field("room_template", roomTemplate.load(std::memory_order_relaxed));
	a_sink.Field("weather_id", currentWeather.load(std::memory_order_relaxed))
		.Field("previous_weather_id", previousWeather.load(std::memory_order_relaxed))
		.Field("transition", transition.load(std::memory_order_relaxed))
		.Field("hour", hour.load(std::memory_order_relaxed))
		.Field("fov", fov.load(std::memory_order_relaxed));
	a_sink.Field("interior_clears", interiorClears.load(std::memory_order_relaxed));
	a_sink.Field("sky_updates", skyUpdates.load(std::memory_order_relaxed))
		.Field("sky_updates_off_render_thread", skyUpdatesOffRenderThread.load(std::memory_order_relaxed))
		.Field("sky_settings_frame", skySettingsFrame.load(std::memory_order_relaxed));
	a_sink.Field("preset_ready", tonemapWanted.load(std::memory_order_acquire))
		.Field("preset_draws", presetDraws.load(std::memory_order_relaxed))
		.Field("fallback_draws", fallbackDraws.load(std::memory_order_relaxed))
		.Field("unfiltered_gamma_draws", gammaDraws.load(std::memory_order_relaxed));
}

void Effects11::OnSkyUpdateColors(RE::Sky*)
{
	skySettingsFrame.store(WorldSettings::Get()->frame, std::memory_order_relaxed);
	++skyUpdates;
	if (::GetCurrentThreadId() != renderThread.load(std::memory_order_relaxed))
		++skyUpdatesOffRenderThread;
}

void Effects11::CheckCommonData()
{
	if (!IsPresetActive()) {
		enableEffect = false;
		WorldSettings::Clear();
		return;
	}

	// FO4: F4CS has no Util::FrameChecker, so the engine frame counter gates the update.
	if (const uint32_t frame = cs::engine::GetFrameCount(); frame != checkedFrame) {
		checkedFrame = frame;

		ENBHelper::Update();

		auto& settingManager = SettingManager::GetSingleton();
		auto& effectManager = EffectManager::GetSingleton();

		// FO4: the main and loading menus are the full-screen menus F4CS tracks, and the feature switch with shader ownership stands for the shader cache.
		enableEffect = !cs::render::GetFrameState().mainOrLoading && IsEnabled() && IsInjectionOperational() && effectManager.IsPresetLoaded();

		effectManager.UpdateCommonData();

		const auto& commonData = effectManager.GetCommonData();
		settingManager.SetTimeOfDayData(commonData.timeOfDay1, commonData.timeOfDay2);
		settingManager.SetWeatherBlendFactors(effectManager.currentWeatherID, effectManager.previousWeatherID, commonData.weather[2]);

		WorldSettings::Publish(frame, enableEffect, GetMainTargetRadianceLimit());
	}
}

bool Effects11::WantsTonemapOwnership()
{
	CheckCommonData();

	// The initialized check must be part of ownership, not just of rendering.
	auto& effectManager = EffectManager::GetSingleton();
	if (!effectManager.IsInitialized() || !effectManager.IsPresetLoaded())
		return false;

	return enableEffect && !effectManager.enbEffect.LeavesFrameToGame();
}

bool Effects11::RenderTonemap(ID3D11DeviceContext* a_context)
{
	// FO4: Tonemap.ps.hlsl reads the chain's result from this slot; a null view sends the draw through the game's own curve.
	ID3D11ShaderResourceView* output = nullptr;
	cs::engine::BindInjectionShaderResources(a_context, cs::render::kEffectOutputSlot.first, 1, &output);
	focusFrame.store(UINT64_MAX, std::memory_order_release);
	unfilteredFrame.store(UINT64_MAX, std::memory_order_release);

	auto& effectManager = EffectManager::GetSingleton();
	if (!effectManager.IsInitialized()) {
		++fallbackDraws;
		return false;
	}

	// FO4: the scene, the game's bloom and its luminance are inputs of the cinematic draw itself; OG swaps the scene and bloom slots, the luminance stays at t2.
	ID3D11ShaderResourceView* inputs[3]{};
	a_context->PSGetShaderResources(0, 3, inputs);
	winrt::com_ptr<ID3D11ShaderResourceView> scene, bloom, adaptation;
	scene.attach(inputs[REX::FModule::IsRuntimeOG() ? 1 : 0]);
	bloom.attach(inputs[REX::FModule::IsRuntimeOG() ? 0 : 1]);
	adaptation.attach(inputs[2]);

	// FO4: this runs inside the game's own draw, so a chain that throws leaves the frame to the game's curve and stays off until the preset is reloaded.
	const auto fail = [&](const char* a_error) {
		effectManager.FailChain(a_error);
		L->error("Effects11 draw failed. {}", a_error);
	};
	try {
		const auto& weather = effectManager.gameWeather;
		currentWeather.store(weather.current, std::memory_order_relaxed);
		previousWeather.store(weather.previous, std::memory_order_relaxed);
		lightingTemplate.store(weather.lightingTemplate, std::memory_order_relaxed);
		roomTemplate.store(weather.roomTemplate, std::memory_order_relaxed);
		transition.store(weather.transition, std::memory_order_relaxed);
		hour.store(weather.hour, std::memory_order_relaxed);
		fov.store(effectManager.GetCommonData().fieldOfView, std::memory_order_relaxed);

		// FO4: the canonical depth costs a copy, so it is asked for only when a technique that will run reads it.
		ID3D11ShaderResourceView* depth = effectManager.NeedsDepth() ? cs::render::GetCinematicDepth(a_context) : nullptr;

		// Only report replacement after the effect chain actually wrote the output.
		if (effectManager.ExecuteEffects(scene.get(), depth, bloom.get(), adaptation.get())) {
			output = effectManager.textureOutput.srv.get();
			cs::engine::BindInjectionShaderResources(a_context, cs::render::kEffectOutputSlot.first, 1, &output);
			if (++presetDraws == 1)
				L->info("Bound preset output on the cinematic draw. Weather {:08X}, game hour {:.2f}.", weather.current, weather.hour);
			const uint32_t frame = cs::render::GetFrameState().engineFrame;
			auto& settingManager = SettingManager::GetSingleton();
			if (settingManager.GetValue<bool>("DisableGameDepthOfField", "EFFECT"))
				focusFrame.store(frame, std::memory_order_release);
			if (!settingManager.GetValue<bool>("UseOriginalColorFilter", "EFFECT"))
				unfilteredFrame.store(frame, std::memory_order_release);
			return true;
		}
	} catch (const std::exception& e) {
		fail(e.what());
	} catch (...) {
		fail("Unknown error.");
	}
	++fallbackDraws;
	return false;
}

void Effects11::ClearInteriorBackground()
{
	if (cs::render::GetFrameState().mainOrLoading || !cs::engine::IsSkylessInterior()) {
		clearOnExit = false;
		return;
	}
	const bool active = cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kEffects11);
	if (!active && !clearOnExit)
		return;

	using Target = RE::BSGraphics::RenderTargetID;
	auto* context = cs::engine::GetImmediateContext();
	auto* main = cs::engine::GetRenderTargetRTV(Target::kMain);
	auto* copy = cs::engine::GetRenderTargetRTV(Target::kMainCopy);
	if (!context || !main || !copy || main == copy)
		return;
	const cs::render::annotation::ScopedEvent event{ "Effects11::InteriorClear" };
	constexpr float black[4]{};
	context->ClearRenderTargetView(main, black);
	context->ClearRenderTargetView(copy, black);
	clearOnExit = active;
	++interiorClears;
	if (!active)
		++handoverClears;
}
