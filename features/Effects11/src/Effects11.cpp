#include "Effects11.h"

#include "ENBHelper.h"
#include "Editor/Effects11Editor.h"
#include "EffectManager.h"
#include "PresetManager.h"
#include "SettingManager.h"

#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/CinematicPass.h"
#include "Render/Engine.h"
#include "Render/FrameState.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjection.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "World/Sky.h"

namespace
{
	auto* L = cs::log::Get("cs.feature.effects11");

	cs::AutoRegister<Effects11> autoRegister;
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

bool Effects11::IsUseEffectEnabled() const
{
	return IsLoaded() && SettingManager::GetSingleton().GetValue<bool>("UseEffect", "GLOBAL");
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
		L->warn("[EFFECTS11] Could not clear the skyless interior background before deferred lighting");
}

void Effects11::OnD3D11Ready(IDXGIAdapter*, ID3D11Device*)
{
	// FO4: F4CS has no preset packs, so the feature's own setting names the preset; without one the default stays.
	auto& presetManager = PresetManager::GetSingleton();
	presetManager.DiscoverPresets();
	selectedPreset = live.Get().preset;
	if (!selectedPreset.empty())
		presetManager.SetActivePreset(selectedPreset);
	EffectManager::GetSingleton().Initialize();

	// FO4: the game keeps drawing the cinematic pass; these shaders replace ISHDR on that draw and read the chain's result.
	const char* runtime = REX::FModule::IsRuntimeOG() ? "OG" : (REX::FModule::IsRuntimeAE() ? "AE" : "NG");
	const auto normal = cs::util::CompilePixelShader("Effects11/Cinematic", L"Data\\Shaders\\FO4\\Effects11\\Tonemap.ps.hlsl", { { runtime, "1" } });
	const auto fade = cs::util::CompilePixelShader("Effects11/CinematicFade", L"Data\\Shaders\\FO4\\Effects11\\Tonemap.ps.hlsl", { { runtime, "1" }, { "FADE", "1" } });
	if (!cs::engine::RegisterCinematicTonemap(
			*this, cs::engine::TonemapMode::kEffects11, normal.get(), fade.get(),
			[](ID3D11DeviceContext* a_context) noexcept { GetSingleton()->RenderTonemap(a_context); },
			[]() noexcept { return GetSingleton()->tonemapWanted.load(std::memory_order_acquire) && !cs::render::GetFrameState().mainOrLoading; },
			// FO4: a preset with DisableGameDepthOfField drops the game's blur on a frame that got a preset image.
			{ .skipDof = []() noexcept { return cs::engine::CanOverrideGameDof(GetSingleton()->focusFrame.load(std::memory_order_acquire)); } }))
		throw std::runtime_error("Could not register the Effects 11 cinematic shaders.");

	resourcesReady = true;
	SyncPresetActive();
}

void Effects11::Prepass()
{
	if (!resourcesReady)
		return;

	// FO4: the selected preset is a live F4CS setting, so a change is applied here on the render thread.
	if (const auto& preset = live.Get().preset; preset != selectedPreset) {
		selectedPreset = preset;
		if (!selectedPreset.empty())
			PresetManager::GetSingleton().SwitchPreset(selectedPreset);
	}

	SyncPresetActive();

	// FO4: the framework may ask for ownership from any thread, so the answer is taken here once per frame.
	tonemapWanted.store(WantsTonemapOwnership(), std::memory_order_release);
}

void Effects11::SyncPresetActive()
{
	// FO4: no game shader compiles against the preset state and the framework arbitrates tonemap owners, so it changes at once.
	presetActive = IsPresetEnabled();
	// CheckCommonData only clears this when a hook calls it, which may not happen outside the world.
	if (!presetActive)
		enableEffect = false;
}

void Effects11::CollectTelemetry(cs::telemetry::Sink& a_sink) const
{
	a_sink.Field("preset_ready", tonemapWanted.load(std::memory_order_acquire))
		.Field("preset_draws", presetDraws.load(std::memory_order_relaxed))
		.Field("fallback_draws", fallbackDraws.load(std::memory_order_relaxed))
		.Field("interior_clears", interiorClears.load(std::memory_order_relaxed));
}

void Effects11::CheckCommonData()
{
	if (!IsPresetActive()) {
		enableEffect = false;
		return;
	}

	// FO4: F4CS has no Util::FrameChecker, so the engine frame counter gates the update.
	static uint32_t checkedFrame = UINT32_MAX;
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
	}
}

bool Effects11::WantsTonemapOwnership()
{
	CheckCommonData();

	// The initialized check must be part of ownership, not just of rendering.
	auto& effectManager = EffectManager::GetSingleton();
	if (!effectManager.IsInitialized() || !effectManager.IsPresetLoaded())
		return false;

	return enableEffect && !SettingManager::GetSingleton().GetValue<bool>("UseOriginalPostProcessing", "EFFECT");
}

bool Effects11::RenderTonemap(ID3D11DeviceContext* a_context)
{
	// FO4: Tonemap.ps.hlsl reads the chain's result from this slot; a null view sends the draw through the game's own curve.
	ID3D11ShaderResourceView* output = nullptr;
	cs::engine::BindInjectionShaderResources(a_context, cs::render::kEffectOutputSlot.first, 1, &output);
	focusFrame.store(UINT64_MAX, std::memory_order_release);

	auto& effectManager = EffectManager::GetSingleton();
	if (!effectManager.IsInitialized()) {
		++fallbackDraws;
		return false;
	}

	// FO4: the scene is an input of the cinematic draw itself; OG binds it at t1, NG and AE at t0.
	winrt::com_ptr<ID3D11ShaderResourceView> scene;
	a_context->PSGetShaderResources(REX::FModule::IsRuntimeOG() ? 1 : 0, 1, scene.put());

	// Only report replacement after the effect chain actually wrote the output.
	if (effectManager.ExecuteEffects(scene.get(), cs::render::GetCinematicDepth(a_context))) {
		output = effectManager.textureOutput.srv.get();
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kEffectOutputSlot.first, 1, &output);
		if (++presetDraws == 1)
			L->info("[EFFECTS11] Bound the preset output on the cinematic draw");
		if (SettingManager::GetSingleton().GetValue<bool>("DisableGameDepthOfField", "EFFECT"))
			focusFrame.store(cs::render::GetFrameState().engineFrame, std::memory_order_release);
		return true;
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
}
