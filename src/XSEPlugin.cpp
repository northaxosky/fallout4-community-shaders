#include "BuildIdentity.h"
#include "CSEditor.h"
#include "Compat/Compat.h"
#include "Feature.h"
#include "Host/HostClient.h"
#include "Integrity.h"
#include "Log.h"
#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "Render/CameraCutWatch.h"
#include "Render/ForwardDraw.h"
#include "Render/FrameAnnotations.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameProfiler.h"
#include "Render/ShaderCompileGate.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderSubclassHooks.h"
#include "Render/SwapChainHook.h"
#include "Render/TemporalPipeline.h"
#include "Settings/FeatureConfig.h"
#include "Settings/PresetManager.h"
#include "Settings/SettingsRegistry.h"
#include "Telemetry/Telemetry.h"
#include "World/CelestialTransition.h"
#include "World/SceneResolver.h"

namespace
{
	auto* L = cs::log::Get("cs");
}

extern "C" DLLEXPORT bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface*, F4SE::PluginInfo* a_info)
{
	a_info->infoVersion = F4SE::PluginInfo::kVersion;
	a_info->name = Plugin::NAME.data();
	a_info->version = Plugin::VERSION[0];
	return true;
}

extern "C" DLLEXPORT constinit auto F4SEPlugin_Version = []() noexcept {
	F4SE::PluginVersionData data{};

	data.PluginVersion(Plugin::VERSION);
	data.PluginName(Plugin::NAME.data());
	data.AuthorName("northaxosky");
	data.UsesAddressLibrary(true);
	// NG F4SE checks the 1.10.980 bits; AE F4SE checks 1.11.137.
	data.UsesAddressLibraryNG(true);
	data.UsesSigScanning(false);
	data.IsLayoutDependent(true);
	data.IsLayoutDependentNG(true);
	data.HasNoStructUse(false);
	data.CompatibleVersions({ F4SE::RUNTIME_LATEST });

	return data;
}();

static void OnMessage(F4SE::MessagingInterface::Message* a_msg)
{
	switch (a_msg->type) {
	case F4SE::MessagingInterface::kPostPostLoad:
		cs::FeatureManager::Get().OnPostPostLoadAll();
		cs::render::TemporalPipeline::Get().FreezeRequest();
		cs::host::HostClient::Get().DiscoverAndRegister();
		break;
	case F4SE::MessagingInterface::kGameDataReady:
		cs::FeatureManager::Get().OnDataLoadedAll();
		cs::render::frame_annotations::OnDataLoaded();
		cs::render::TemporalPipeline::Get().OnDataLoaded();
		break;
	case F4SE::MessagingInterface::kPreSaveGame:
	case F4SE::MessagingInterface::kPreLoadGame:
		cs::features::CSEditor::GetSingleton()->OnBeforeSaveOrLoad();
		break;
	default:
		break;
	}
}

extern "C" DLLEXPORT bool F4SEAPI F4SEPlugin_Load(const F4SE::LoadInterface* a_f4se)
{
	F4SE::InitInfo initInfo{};
	initInfo.trampoline = true;
	initInfo.trampolineSize = 1 << 10;
	F4SE::Init(a_f4se, initInfo);

	cs::log::AttachToDefaultLogger();
	auto registry = cs::settings::BuildCoreRegistry();
	registry.push_back(cs::ui::ColorPaletteSection());
	for (auto* feature : cs::FeatureManager::Get().GetRegisteredFeatures()) {
		const auto* live = feature->GetLiveSettings();
		cs::settings::AddFeatureSections(
			registry, feature->GetConfigKey(), feature->GetSettingsSchema(), feature->DefaultLoaded(),
			live ? live->SceneSchema() : cs::settings::SchemaView{},
			feature->SupportsEnableToggle() ? std::optional{ feature->DefaultEnabled() } : std::nullopt);
	}
	const auto config = cs::feature_config::Initialize(std::move(registry));
	if (!config.error.empty())
		L->error("Settings initialization: {}", config.error);
	for (const auto& warning : config.warnings)
		L->warn("{}", warning);
	cs::log::ApplyConfigFromToml(config.root);
	cs::FeatureManager::Get().ApplyShaderOwnership(cs::feature_config::ParseShaderOwnership(config.root).config);
	cs::engine::SetShaderInjectionRuntime(
		REX::FModule::IsRuntimeOG() ? cs::engine::GameRuntime::kOG :
		REX::FModule::IsRuntimeNG() ? cs::engine::GameRuntime::kNG :
									  cs::engine::GameRuntime::kAE);
	cs::compat::Detect();
	cs::integrity::Start();

	L->info("FO4CommunityShaders v{}.{}.{} loaded (build {}, commit {})",
		Plugin::VERSION[0], Plugin::VERSION[1], Plugin::VERSION[2],
		CS_BUILD_DESCRIBE, CS_BUILD_GIT_SHA);

	cs::engine::InstallShaderSubclassHooks();
	cs::engine::InstallShaderCompileLoadGate();
	cs::render::TemporalPipeline::Get().RegisterCreationRouter();

	auto& featureManager = cs::FeatureManager::Get();
	cs::PresetManager::Get().LoadAtBoot();
	featureManager.PrepareAll();
	featureManager.ActivateAll();
	cs::Menu::Get().Load();
	cs::engine::InstallFrameBuffer();
	if (!cs::render::RegisterCameraCutWatch())
		L->error("Camera cut watch registration failed");
	if (!cs::engine::RegisterGameHourWatch())
		L->error("Game hour watch registration failed");
	cs::telemetry::Install();
	if (!cs::render::profiling::InstallDeferredCompositePass())
		L->error("DeferredComposite profiler pass registration failed");
	cs::render::forward_draw::Install();
	cs::render::frame_annotations::Install();
	// Registration closes once the boundary installs.
	cs::scene::InstallResolver();
	cs::render::RegisterPostSwap(&cs::engine::StopShaderCompileOnQuit);
	cs::render::InstallFrameBoundary();
	if (!cs::render::InstallSwapChainHook()) {
		L->error("D3D11 swap-chain hook installation failed");
	}

	const auto messaging = F4SE::GetMessagingInterface();
	messaging->RegisterListener(OnMessage);

	return true;
}
