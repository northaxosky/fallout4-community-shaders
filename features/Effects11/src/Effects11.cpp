#include "Effects11.h"

#include "CloudShadows.h"
#include "ENBHelper.h"
#include "Editor/Effects11Editor.h"
#include "EffectManager.h"
#include "PresetManager.h"
#include "SettingManager.h"
#include "SkySync.h"
#include "TerrainShadows.h"
#include "WorldSettings.h"

#include "RE/B/BSTimer.h"
#include "RE/I/ImageSpaceManager.h"
#include "RE/P/PowerArmor.h"
#include "RE/S/Sky.h"
#include "RE/S/Sun.h"
#include "RE/T/TESWeather.h"

#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/CinematicPass.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/ForwardDraw.h"
#include "Render/FrameBindings.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"
#include "Render/RenderHooks.h"
#include "Render/ScopedContextState.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SharedDataLayout.h"
#include "Render/SkyReflectionCube.h"
#include "Render/SubstrateSlots.h"
#include "Settings/FeatureConfig.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "World/Moon.h"
#include "World/Sky.h"
#include "World/SkyHooks.h"
#include "World/Weather.h"

#include <REX/TScopeExit.h>
#include <algorithm>
#include <cmath>

namespace
{
	float Precipitation()
	{
		if (cs::engine::IsSkylessInterior())
			return 0;
		const auto weather = cs::engine::SnapshotWeather();
		const auto wet = [](const RE::TESWeather* w) {
			using Weather = RE::TESWeather;
			if (!w)
				return false;
			const auto flags = w->weatherData[static_cast<unsigned>(Weather::WeatherData::kFlags)];
			return (flags & static_cast<int>(Weather::WeatherDataFlags::kRainy)) ||
			       (w->precipitationData && !(flags & static_cast<int>(Weather::WeatherDataFlags::kSnow)));
		};
		const float now = wet(weather.current) ? 1.f : 0.f;
		return weather.previous ? std::lerp(wet(weather.previous) ? 1.f : 0.f, now, std::clamp(weather.transitionPct, 0.f, 1.f)) : now;
	}

	auto* L = cs::log::Get("cs.feature.effects11");

	cs::AutoRegister<Effects11> autoRegister;

	std::string StoredPresetId(const std::string& a_stored)
	{
		return a_stored == cs::features::effects::kLegacyPreset ? std::string(PresetManager::kLegacyPresetId) : a_stored;
	}

	float MoonVisibility(const RE::Moon* moon)
	{
		if (!moon || !moon->root || !moon->moonNode || !moon->moonMesh ||
		    moon->root->GetAppCulled() || moon->moonNode->GetAppCulled())
			return 0.0f;
		const auto* property = cs::engine::GetSkyShaderProperty(moon->moonMesh.get());
		return property ? property->kBlendColor.a : 0.0f;
	}

	const RE::Moon* SelectRayMoon(const RE::Sky& sky, const cs::features::SkySync& sync)
	{
		using cs::features::sky_sync::MoonSource;
		using NightCaster = cs::features::SkySync::NightCaster;
		const auto night = sync.GetNightCaster();
		const auto first = MoonVisibility(sky.masser);
		const auto second = MoonVisibility(sky.secunda);
		if (night == NightCaster::kNone)
			return nullptr;
		auto source = sync.GetMoonSettings().MoonLightSource;
		if (night == NightCaster::kMasser)
			source = MoonSource::kMasser;
		else if (night == NightCaster::kSecunda)
			source = MoonSource::kSecunda;
		if (source == MoonSource::kSecunda || (source == MoonSource::kBrightest && second > first))
			return second > 0.0f ? sky.secunda : nullptr;
		return first > 0.0f ? sky.masser : nullptr;
	}

	// Both shafts start from the authored disc tint. The final shader owns the sRGB transfer.
	cs::features::effects::RayLight SelectRayLight(const RE::Sky& sky, const WorldSettings& settings, float visibility)
	{
		cs::features::effects::RayLight light;
		const auto& data = settings.perFrame;
		if (settings.sunRays && visibility > 0.0f && sky.sun) {
			const auto* prop = cs::engine::GetSkyShaderProperty(sky.sun->sunBase.get());
			if (!prop || !cs::engine::TryGetSunDiscDirectionWS(light.direction[0], light.direction[1], light.direction[2]))
				return {};
			const auto& tint = prop->kBlendColor;
			light.color = { tint.r * visibility, tint.g * visibility, tint.b * visibility };
			light.billboardTan = data.SunBillboardTan;
		} else if (settings.moonRays) {
			const auto& sync = *cs::features::SkySync::GetSingleton();
			const auto* moon = SelectRayMoon(sky, sync);
			if (!moon)
				return {};
			const bool masser = moon == sky.masser;
			const auto& phase = sync.GetMoonSettings();
			const auto& base = masser ? cs::engine::moon::kMasserBaseColor : cs::engine::moon::kSecundaBaseColor;
			const auto color = cs::engine::moon::GetLightColor(sky, moon, base,
				phase.NewMoonIntensity, phase.CrescentMoonIntensity, phase.FullMoonIntensity).GetColor();
			auto dir = moon->root->world.translate - sky.root->world.translate;
			if (dir.SqrLength() <= 1e-8f)
				dir = cs::engine::moon::GetDirection(*moon);
			light.direction = { dir.x, dir.y, dir.z };
			light.color = { color.x, color.y, color.z };
			light.sun = false;
			light.billboardTan = masser ? data.MasserBillboardTan : data.SecundaBillboardTan;
		} else {
			return {};
		}

		auto& manager = SettingManager::GetSingleton();
		const auto index = [&](const char* key, float low, float high) {
			const float value = manager.GetValue<float>(key, "RAYS");
			return std::isfinite(value) ? static_cast<int>(std::lround(std::clamp(value, low, high))) : 0;
		};
		light.quality = index("Quality", -2.0f, 2.0f);
		light.type = index(light.sun ? "Type" : "MoonType", 0.0f, 4.0f);
		light.multiplier = manager.GetInterpolatedTimeOfDayValue(light.sun ? "SunRaysMultiplier" : "MoonRaysMultiplier", "RAYS");
		if (light.sun) {
			light.skyAmount = manager.GetInterpolatedTimeOfDayValue("SkyColorAmount", "RAYS");
			light.linearMath = manager.GetValue<bool>("UseLinearMath", "RAYS");
			std::ranges::copy(data.VolumetricRaysSkyColor, light.horizon.begin());
		}
		return light;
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
	cs::settings::SettingsEdit edit{ *this };
	edit.Bind(live).Choice(&cs::features::effects::Settings::passes, { .label = "Preset passes" });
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

	const auto godrays = [](RE::Sky*, RE::NVGodrays::MediumSettings& a_medium, RE::NVGodrays::PostprocessSettings& a_post) {
		const auto settings = WorldSettings::Get();
		if (!GetSingleton()->IsEnabled() || !GetSingleton()->IsInjectionOperational() || !settings->enableEffect || settings->originalObjects)
			return;
		if (!settings->interior || settings->godrayIntensity > 0.0f)
			a_post.intensity *= settings->godrayIntensity;
		if (!settings->filterGodrays || settings->interior)
			return;
		// The FO4 atmospheric pass takes three scattering coefficients rather than Skyrim's ray colour.
		const auto& data = settings->perFrame;
		const auto& tint = data.VolumetricRaysColorFilter;
		const auto filter = [&](RE::NiPoint3& v) {
			const float mean = (v.x + v.y + v.z) / 3.0f;
			const auto channel = [&](float c, float t) { return std::max(0.0f, std::lerp(c, mean, data.VolumetricRaysDesaturation) * t); };
			v = { channel(v.x, tint[0]), channel(v.y, tint[1]), channel(v.z, tint[2]) };
		};
		filter(a_medium.airScatter);
		filter(a_medium.forwardScatter);
		filter(a_medium.backScatter);
	};
	if (!cs::engine::RegisterPostGodraySettings(*this, godrays))
		L->warn("Could not follow the godray settings update.");

	environmentReady = cs::engine::RegisterFeatureShaderBindings(cs::features::effects::kEnvironmentName, ambientDefines);
	cloudsReady = cs::engine::RegisterFeatureShaderBindings(cs::features::effects::kCloudName, cloudDefines,
		[](cs::engine::ShaderReplacementRegistration& a_registration) {
			a_registration.bind = [](ID3D11DeviceContext*) {
				if (cs::render::forward_draw::IsWorldSunDisc() &&
					cs::engine::ActiveShaderInjectionVariantHasDefine(cs::engine::ShaderInjectionTarget::kBsSky, "EFFECTS11_CLOUDS"))
					EffectManager::GetSingleton().enbAdaptation.ConfirmSunMask(cs::engine::GetFrameCount());
			};
		});
	flareReady = cs::engine::RegisterFeatureShaderBindings(cs::features::effects::kFlareName, flareDefines);
	wetReady = cs::engine::RegisterFeatureShaderBindings(cs::features::effects::kWetName, wetDefines);
	waterReady = cs::engine::RegisterFeatureShaderBindings(cs::features::effects::kWaterName, waterDefines);
	materialsReady = cs::engine::RegisterFeatureShaderBindings(cs::features::effects::kMaterialName, materialDefines,
		[this](cs::engine::ShaderReplacementRegistration& a_registration) {
			a_registration.bind = [this](ID3D11DeviceContext* a_context) {
				auto* view = dropScene.Get(cs::render::GetFrameState().engineFrame);
				cs::engine::BindInjectionShaderResources(a_context, cs::render::kDropSceneSlot.first, 1, &view);
			};
		});
	// Draw after the sky, before the FSR reactive mask and rain background take their copies.
	if (!cs::engine::RegisterPostForwardSky(*this, [this] { DrawRays(); }, cs::engine::HookPriority::Early))
		L->warn("Could not register optional volumetric and celestial rays.");
	if (materialsReady && !cs::engine::RegisterPostForwardSky(*this, [this] { CaptureDrops(); }))
		L->warn("Could not register the rain background.");
	if (!environmentReady || !cloudsReady)
		L->warn("Preset shader registration incomplete. Environment {}, sky {}.", environmentReady, cloudsReady);
}

bool Effects11::PrepareInjectionVariants(std::string&)
{
	// Missing optional targets must not disable a working cinematic route.
	const auto check = [&](bool& a_ready, std::string_view a_name) {
		std::string error;
		if (!a_ready || !RequireSharedData(error) || !cs::engine::ValidateShaderInjectionRoutes(a_name, error)) {
			a_ready = false;
			L->warn("{} unavailable. {}", a_name, error);
		}
	};
	check(cloudsReady, cs::features::effects::kCloudName);
	check(environmentReady, cs::features::effects::kEnvironmentName);
	check(flareReady, cs::features::effects::kFlareName);
	check(wetReady, cs::features::effects::kWetName);
	check(waterReady, cs::features::effects::kWaterName);
	check(materialsReady, cs::features::effects::kMaterialName);
	return true;
}

void Effects11::OnEnabledChanged(bool a_enabled) noexcept
{
	if (!a_enabled) {
		commonFrame.store(UINT32_MAX, std::memory_order_release);
		tonemapWanted.store(false, std::memory_order_release);
		WorldSettings::Clear();
	}
}

void Effects11::OnD3D11Ready(IDXGIAdapter*, ID3D11Device*)
{
	checkedFrame = UINT32_MAX;
	commonFrame.store(UINT32_MAX, std::memory_order_release);
	rays.Reset();
	rayState = nullptr;
	rayFrame = UINT64_MAX;
	dropScene = {};
	dropRequest = UINT64_MAX;
	// The stored ID distinguishes a unified pack from a standalone preset with the same name.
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
						L->info("Bypassing the Fallout 4 image-space LUT for the preset."); },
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
	// Fall back to the prepass if this frame had no camera for the first shared upload.
	tonemapWanted.store(WantsTonemapOwnership(), std::memory_order_release);
}

void Effects11::ApplyPreset()
{
	renderThread.store(::GetCurrentThreadId(), std::memory_order_relaxed);

	// FO4: the selected preset is a live F4CS setting, so a change is applied here on the render thread.
	if (const auto& preset = live.Get().preset; preset != selectedPreset) {
		selectedPreset = preset;
		auto& presetManager = PresetManager::GetSingleton();
		// FO4: an emptied setting returns at once to the selection a fresh start makes.
		if (!presetManager.SwitchPreset(selectedPreset.empty() ? presetManager.GetDefaultPresetId() : StoredPresetId(selectedPreset))) {
			// FO4: a refused preset would be the one the next launch starts with, so the setting goes back to the preset that runs.
			cs::render::PostToFrame([this, id = presetManager.GetActivePresetId()] {
				toml::table values;
				values.insert_or_assign("preset", id.empty() ? std::string(cs::features::effects::kLegacyPreset) : id);
				std::string error;
				if (!cs::FeatureManager::Get().CommitLiveSettings(*this, values, cs::settings::Scope::kAll, cs::settings::Persist::kNow, "Effects11::ApplyPreset", error))
					L->warn("Could not store the preset that is running: {}", error);
			});
		}
	}

	SyncPresetActive();
}

void Effects11::WriteSharedFrameData(cs::render::SharedDataCB& a_frame)
{
	const auto settings = WorldSettings::Get();
	const bool skyPass = cloudsReady && !settings->originalObjects && settings->skyEnabled;
	if (!settings->enableEffect || (!skyPass && !settings->perFrame.EnableVolumetricRays) || !cs::engine::IsFullSky())
		return;
	const auto* sky = RE::Sky::GetSingleton();
	if (!sky || !sky->root)
		return;

	// Sky scatter uses the disc's blend colour and fade. Directional light may come from a different caster.
	if (const auto* disc = sky->sun ? cs::engine::GetSkyShaderProperty(sky->sun->sunBase.get()) : nullptr) {
		const auto& c = disc->kBlendColor;
		const float fade = cs::engine::SunDiscVisibility();
		a_frame.SunColor = { c.r * fade, c.g * fade, c.b * fade, fade };
	}

	if (!skyPass)
		return;
	const auto& phase = cs::features::SkySync::GetSingleton()->GetMoonSettings();
	const auto moon = [&](const RE::Moon* body, const cs::engine::moon::LightColor& base, DirectX::XMFLOAT4& direction, DirectX::XMFLOAT4& color) {
		if (!body || !body->root || body->root->GetAppCulled() || body->root->local.translate.SqrLength() <= 1e-8f)
			return;
		const auto dir = cs::engine::moon::GetDirection(*body);
		direction = { dir.x, dir.y, dir.z, 0.0f };
		color = cs::engine::moon::GetLightColor(*sky, body, base, phase.NewMoonIntensity, phase.CrescentMoonIntensity, phase.FullMoonIntensity).GetColor();
	};
	moon(sky->masser, cs::engine::moon::kMasserBaseColor, a_frame.MasserDirection, a_frame.MasserColor);
	moon(sky->secunda, cs::engine::moon::kSecundaBaseColor, a_frame.SecundaDirection, a_frame.SecundaColor);
}

void Effects11::WriteSharedData(cs::render::SharedFeatureDataCB& a_feature, cs::render::FO4SharedDataCB& a_fo4)
{
	// FO4: an error here would leave every feature without its shared data, so it only turns this feature off.
	cs::FeatureManager::Get().RunRuntimeCallback(*this, "WriteSharedData", [&] {
		CheckCommonData();
		const auto settings = WorldSettings::Get();
		if (!settings->enableEffect)
			return;
		if (settings->originalObjects) {
			// Only the independent fullscreen pass may read preset values here.
			const auto& data = settings->perFrame;
			if (data.EnableVolumetricRays) {
				auto& target = a_feature.enbSettings;
				target.EnableVolumetricRays = 1;
				target.VolumetricRaysIntensity = data.VolumetricRaysIntensity;
				target.VolumetricRaysDensity = data.VolumetricRaysDensity;
				target.VolumetricRaysSkyColorAmount = data.VolumetricRaysSkyColorAmount;
				target.VolumetricRaysSampleCount = data.VolumetricRaysSampleCount;
				std::ranges::copy(data.VolumetricRaysSkyColor, target.VolumetricRaysSkyColor);
			}
			return;
		}
		lighting = settings->lighting;
		if (IsHandedOff(E11Handoff::Feature::CloudShadows)) {
			lighting.cloudShadows.reset();
			lighting.cloudOpacity.reset();
		}
		if (IsHandedOff(E11Handoff::Feature::IBL))
			lighting.imageBased.reset();
		a_feature.enbSettings = settings->perFrame;
		WriteMaterialData(a_feature, a_fo4, *settings);
		const auto ownership = cs::engine::GetShaderOwnershipConfig();
		const auto enabled = [&](auto target) { return ownership.targets[target]; };
		if (environmentReady && std::ranges::all_of(cs::features::effects::kAmbientDefines.targets, enabled)) {
			// Fallout 4 raises the encoded weather gradient to 2.2 before applying this scale.
			a_fo4.PresetAmbient = std::pow(std::max(0.0f, settings->ambient), 2.2f);
			const auto& light = settings->materials;
			a_fo4.PresetSpecular = light.specular;
			a_fo4.PresetPower = light.power;
			a_fo4.PresetReflections = light.reflections;
			a_fo4.PresetCaustics = light.caustics;
			if (light.skyTop > 0 || light.skyBottom > 0) {
				if (const auto* sky = RE::Sky::GetSingleton(); sky && cs::engine::IsFullSky() && !cs::engine::IsSkyHidden()) {
					const auto radiance = [&](std::size_t index, float intensity) {
						const auto& color = sky->skyColor[index];
						const auto linear = [intensity](float channel) { return std::pow(std::max(0.f, channel), 2.2f) * intensity; };
						return DirectX::XMFLOAT4{ linear(color.r), linear(color.g), linear(color.b), 0 };
					};
					a_fo4.PresetSkyTop = radiance(RE::TESWeather::kSkyUpper, light.skyTop);
					a_fo4.PresetSkyBottom = radiance(RE::TESWeather::kSkyLower, light.skyBottom);
				}
			}
			const auto& point = settings->pointLighting;
			a_fo4.PresetLight = { point.curve, point.desaturation, point.intensity, settings->ambientDesaturation };
			a_fo4.PresetFog = { settings->fogAmount, settings->fogPower, settings->fogDistanceFade, settings->fogVerticalFade };
			a_fo4.PresetFogColor = { settings->fogDistanceColor, settings->fogVerticalColor, settings->fogSunIntensity, settings->fogSunDesaturation };
			const auto& tint = settings->fogSunFilter;
			a_fo4.PresetFogSun = { tint.x, tint.y, tint.z, 0.0f };
		}
		if (cloudsReady && settings->skyEnabled && enabled(cs::engine::ShaderInjectionTarget::kBsSky)) {
			a_fo4.PresetSky = 1;
			EffectManager::GetSingleton().enbAdaptation.SetSunMask(settings->frame, settings->perFrame);
			a_fo4.PresetCloudOpacity = settings->cloudOpacity;
		}
	});
}

void Effects11::WriteMaterialData(cs::render::SharedFeatureDataCB& a_feature, cs::render::FO4SharedDataCB& a_fo4, const WorldSettings& a_settings)
{
	using Target = cs::engine::ShaderInjectionTarget;
	const auto& targets = cs::engine::GetShaderOwnershipConfig().targets;
	const auto& material = a_settings.materials;
	if (wetReady && targets[Target::kDeferredPrepass]) {
		a_fo4.PresetPuddles = material.puddles;
		if (lighting.complexParallax.value_or(false))
			a_fo4.PresetParallax = lighting.parallaxQuality < 0 ? 1 : lighting.parallaxQuality;
	}
	if (flareReady && targets[Target::kImageSpace])
		a_fo4.PresetFlare = material.flare;
	if (waterReady && targets[Target::kBsWater] && a_feature.enbSettings.EnableWater) {
		a_fo4.PresetWater = material.water;
		a_fo4.PresetFlatness = material.flatness;
		a_fo4.PresetDispersion = material.dispersion;
		a_fo4.PresetDisplacement = material.displacement;
		a_fo4.PresetWaterSSR = material.selfReflection;
	}
	if (!materialsReady || !targets[Target::kEffect])
		return;
	a_fo4.PresetMaterials = 1;
	if (!material.drops)
		return;
	auto& drops = a_feature.rainRefractionSettings;
	drops.Enable = 1;
	drops.MotionStretch = material.stretch;
	drops.MotionTransparency = material.transparency;
	a_fo4.PresetDrops = material.tint;
	a_fo4.PresetDropSamples = material.supersample ? 4u : 1u;
	a_fo4.PresetDropTexture = material.originalTexture;
	a_fo4.PresetMotionBlur = material.blur;
	const float strength = Precipitation();
	a_fo4.PresetSplash = material.splash * strength;
	if (strength > 0 && material.refraction > 0) {
		dropRequest = cs::render::GetFrameState().engineFrame;
		a_fo4.PresetRefraction = material.refraction;
		if (material.visor && RE::PowerArmor::PlayerInPowerArmor())
			a_fo4.PresetVisor = strength * material.refraction;
	}
}

void Effects11::DrawRays()
try {
	const auto settings = WorldSettings::Get();
	const auto& data = settings->perFrame;
	if (!settings->enableEffect || (!data.EnableVolumetricRays && !settings->sunRays && !settings->moonRays)) {
		if (rayState) {
			rays.Reset();
			rayState = nullptr;
		}
		return;
	}
	const auto state = cs::render::GetFrameState();
	if (rayFrame == state.engineFrame || settings->frame != state.engineFrame || state.mainOrLoading ||
	    !IsEnabled() || !IsInjectionOperational() || !IsPresetActive() || settings->interior ||
	    cs::engine::IsInterior() || cs::engine::IsSkyHidden() ||
	    cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kPostProcessing))
		return;
	const auto* sky = RE::Sky::GetSingleton();
	if (!sky || !sky->root)
		return;

	cs::features::effects::RayFrame input;
	const float visibility = cs::engine::SunDiscVisibility();
	float sunX, sunY, sunZ;
	input.volume = data.EnableVolumetricRays && visibility > 0.0f && cs::engine::TryGetSunDiscDirectionWS(sunX, sunY, sunZ) &&
	               data.VolumetricRaysSampleCount > 0 &&
	               data.VolumetricRaysIntensity > 0.0f && std::isfinite(data.VolumetricRaysIntensity) &&
	               std::isfinite(data.VolumetricRaysDensity) && std::isfinite(data.VolumetricRaysSkyColorAmount);
	input.light = SelectRayLight(*sky, *settings, visibility);
	if (!input.volume && !(input.light.multiplier > 0.0f))
		return;

	const auto camera = cs::engine::GetCapturedWorldCameraRecord(state.engineFrame);
	auto* context = cs::engine::GetImmediateContext();
	input.target = cs::engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kMain);
	input.depth = cs::render::GetCanonicalSceneDepthSRV();
	auto* device = cs::engine::GetDevice();
	if (!camera || !context || !device || !input.target || !input.depth || !cs::render::IsSharedDataReady()) {
		++raySkips;
		return;
	}
	input.camera = &*camera;
	input.size = cs::render::GetRenderResolution();
	input.linear = cs::render::GetLinearClampSampler();
	const auto& effects = EffectManager::GetSingleton();
	input.quad = effects.quadVertexBuffer.get();
	input.layout = effects.inputLayout.get();
	input.raster = effects.rasterizerState.get();
	input.vertex = effects.copyVertexShader.get();

	// The producers already rejected stale captures at the prepass. Keep only
	// these two views across the state swap, never across frames or resizes.
	winrt::com_ptr<ID3D11ShaderResourceView> clouds, terrain;
	const auto* cloudSource = cs::features::CloudShadows::GetSingleton();
	if (cloudSource->IsHealthy() && cloudSource->IsEnabled() && cloudSource->IsInjectionOperational() &&
		cs::engine::GetSkyReflectionCubeSRV())
		context->PSGetShaderResources(cs::render::kCloudShadowsSlot.first, 1, clouds.put());
	const auto* terrainSource = cs::features::TerrainShadows::GetSingleton();
	if (input.volume && terrainSource->IsHealthy() && terrainSource->IsEnabled() && terrainSource->IsInjectionOperational())
		context->PSGetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, terrain.put());
	input.clouds = clouds.get();
	input.terrain = terrain.get();

	if (!rayState)
		rayState = cs::render::CreateContextState(device);
	const cs::render::annotation::ScopedEvent event{ "Effects11::Rays" };
	const cs::render::ScopedContextState isolated(context, rayState.get());
	if (!isolated.IsActive()) {
		++raySkips;
		return;
	}
	const REX::TScopeExit clear{ [context]() noexcept {
		// Drop all temporary bindings before restoring the engine state. The
		// shared binding cache cannot see a D3D11 context-state swap.
		context->ClearState();
		cs::engine::InvalidateFrameBindings();
	} };
	cs::render::BindSharedData(context, cs::engine::ShaderStage::kPixel);
	static const cs::features::effects::Rays::Compiler compiler{
		[](const wchar_t* path, const auto& defs) { return cs::util::CompilePixelShader((std::wstring(L"Data\\Shaders\\") + path).c_str(), defs); },
		[](const wchar_t* path, const auto& defs) { return cs::util::CompileComputeShader((std::wstring(L"Data\\Shaders\\") + path).c_str(), defs); }
	};
	const auto result = rays.Draw(context, input, compiler);
	if (result.volume || result.shafts)
		rayFrame = state.engineFrame;
	if (result.volume)
		++volumetricFrames;
	if (result.shafts) {
		if (input.light.sun)
			++sunRayFrames;
		else
			++moonRayFrames;
	}
	if (result.failed && ++rayFailures == 1)
		L->warn("Skipped an optional ray pass because its inputs or shaders were unavailable.");
} catch (...) {
	// A device allocation or compiler failure must not take down the cinematic chain.
	if (++rayFailures == 1)
		L->warn("Optional ray pass failed: {}", cs::util::CurrentExceptionMessage());
}

void Effects11::CaptureDrops()
{
	const auto frame = cs::render::GetFrameState().engineFrame;
	if (dropRequest != frame || !IsEnabled())
		return;
	// A scene-only preview still needs the rain background, even with the game tonemap.
	if (live.Get().UsesPost() ? !cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kEffects11) :
								!WorldSettings::Get()->enableEffect)
		return;
	dropRequest = UINT64_MAX;
	const cs::render::annotation::ScopedEvent event{ "Effects11::DropScene" };
	const auto size = cs::render::GetRenderResolution().render;
	auto* scene = cs::engine::GetRenderTargetSRV(RE::BSGraphics::RenderTargetID::kMain);
	if (dropScene.Capture(cs::engine::GetImmediateContext(), scene, size.width, size.height, frame))
		++dropCopies;
	else
		++dropSkips;
}

void Effects11::SyncPresetActive()
{
	// Preset changes only affect constants. The registered variants remain available across switches.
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
	a_sink.Field("volumetric_ray_frames", volumetricFrames.load(std::memory_order_relaxed))
		.Field("sun_ray_frames", sunRayFrames.load(std::memory_order_relaxed))
		.Field("moon_ray_frames", moonRayFrames.load(std::memory_order_relaxed))
		.Field("ray_skips", raySkips.load(std::memory_order_relaxed))
		.Field("ray_failures", rayFailures.load(std::memory_order_relaxed));
	a_sink.Field("drop_copies", dropCopies.load(std::memory_order_relaxed)).Field("drop_skips", dropSkips.load(std::memory_order_relaxed));
	a_sink.Field("handover_clears", handoverClears.load(std::memory_order_relaxed));
	a_sink.Field("common_frame", commonFrame.load(std::memory_order_acquire));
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
	a_sink.Field("scene_active", WorldSettings::Get()->enableEffect)
		.Field("preset_ready", tonemapWanted.load(std::memory_order_acquire))
		.Field("preset_draws", presetDraws.load(std::memory_order_relaxed))
		.Field("fallback_draws", fallbackDraws.load(std::memory_order_relaxed))
		.Field("unfiltered_gamma_draws", gammaDraws.load(std::memory_order_relaxed));
}

void Effects11::OnSkyUpdateColors(RE::Sky* a_sky)
{
	const auto settings = WorldSettings::Get();
	if (a_sky && IsEnabled() && IsInjectionOperational() && settings->enableEffect) {
		const auto* imageSpace = RE::ImageSpaceManager::GetSingleton();
		const float scale = imageSpace ? imageSpace->currentEOFData.baseData.hdrData.sunlightScale : 1.0f;
		const auto* sync = cs::features::SkySync::GetSingleton();
		settings->ApplySky(*a_sky, scale, sync->UsesNightLight(*a_sky), sync->MoonColorWeight(*a_sky));
	}
	skySettingsFrame.store(settings->frame, std::memory_order_relaxed);
	++skyUpdates;
	if (::GetCurrentThreadId() != renderThread.load(std::memory_order_relaxed))
		++skyUpdatesOffRenderThread;
}

void Effects11::CheckCommonData()
{
	// FO4 packs the material and sky constants before Prepass, then refreshes
	// the material constants after it. Use one preset and one timer tick for both.
	const uint32_t frame = cs::engine::GetFrameCount();
	if (!resourcesReady || checkedFrame == frame)
		return;
	checkedFrame = frame;
	ApplyPreset();
	if (!IsPresetActive() || !IsEnabled() || !IsInjectionOperational() || cs::render::GetFrameState().mainOrLoading ||
		cs::engine::IsCinematicTonemapEnabled(cs::engine::TonemapMode::kPostProcessing)) {
		enableEffect = false;
		commonFrame.store(UINT32_MAX, std::memory_order_release);
		WorldSettings::Clear();
		return;
	}

	ENBHelper::Update();

	auto& settingManager = SettingManager::GetSingleton();
	auto& effectManager = EffectManager::GetSingleton();

	// FO4: the main and loading menus are the full-screen menus F4CS tracks, and the feature switch with shader ownership stands for the shader cache.
	enableEffect = cs::engine::GetShaderOwnershipConfig().enableShaders && effectManager.IsPresetLoaded();

	// Use the same unscaled frame time as FO4 post-processing and the shared shader data.
	const auto* timer = RE::BSTimer::GetSingleton();
	effectManager.UpdateCommonData(timer ? timer->realTimeDelta : 0.0f);

	const auto& commonData = effectManager.GetCommonData();
	// Scene-only presets update the weather without taking the cinematic draw.
	const auto& weather = effectManager.gameWeather;
	currentWeather.store(weather.current, std::memory_order_relaxed);
	previousWeather.store(weather.previous, std::memory_order_relaxed);
	lightingTemplate.store(weather.lightingTemplate, std::memory_order_relaxed);
	roomTemplate.store(weather.roomTemplate, std::memory_order_relaxed);
	transition.store(weather.transition, std::memory_order_relaxed);
	hour.store(weather.hour, std::memory_order_relaxed);
	fov.store(commonData.fieldOfView, std::memory_order_relaxed);
	commonFrame.store(frame, std::memory_order_release);

	settingManager.SetTimeOfDayData(commonData.timeOfDay1, commonData.timeOfDay2);
	settingManager.SetWeatherBlendFactors(effectManager.currentWeatherID, effectManager.previousWeatherID, commonData.weather[2]);

	// Both halves use the same time and weather. The switch never changes the preset's INI.
	if (live.Get().UsesScene())
		WorldSettings::Publish(frame, enableEffect, GetMainTargetRadianceLimit());
	else
		WorldSettings::Clear();
}

bool Effects11::WantsTonemapOwnership()
{
	CheckCommonData();

	// The initialized check must be part of ownership, not just of rendering.
	auto& effectManager = EffectManager::GetSingleton();
	if (!effectManager.IsInitialized() || !effectManager.IsPresetLoaded())
		return false;

	return enableEffect && live.Get().UsesPost() && !effectManager.enbEffect.LeavesFrameToGame();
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
		// FO4: the canonical depth costs a copy, so it is asked for only when a technique that will run reads it.
		ID3D11ShaderResourceView* depth = effectManager.NeedsDepth() ? cs::render::GetCinematicDepth(a_context) : nullptr;

		// Only report replacement after the effect chain actually wrote the output.
		if (!cloudsReady || !IsInjectionOperational() || !cs::engine::GetShaderOwnershipConfig().targets[cs::engine::ShaderInjectionTarget::kBsSky])
			effectManager.enbAdaptation.ClearSunMask();
		if (effectManager.ExecuteEffects(scene.get(), depth, bloom.get(), adaptation.get())) {
			output = effectManager.textureOutput.srv.get();
			cs::engine::BindInjectionShaderResources(a_context, cs::render::kEffectOutputSlot.first, 1, &output);
			if (++presetDraws == 1) {
				const auto& weather = effectManager.gameWeather;
				L->info("Bound preset output on the cinematic draw. Weather {:08X}, game hour {:.2f}.", weather.current, weather.hour);
			}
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
