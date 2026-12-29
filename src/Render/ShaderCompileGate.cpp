#include "Render/ShaderCompileGate.h"

#include "Log.h"
#include "Render/FrameState.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderVariantCompilation.h"
#include "Settings/FeatureConfig.h"
#include "Settings/SettingsRegistry.h"
#include "Utils/WinApi.h"

#include <RE/B/BSInputEventUser.h>
#include <RE/B/ButtonEvent.h>
#include <RE/M/Main.h>
#include <RE/M/MenuControls.h>

#include <algorithm>
#include <atomic>
#include <thread>

namespace cs::engine
{
	namespace
	{
		auto* L = cs::log::Get("cs.shadercache");

		// Smaller batches are incremental discoveries, not the startup compile.
		constexpr std::uint32_t kStartupBatchMinimum = 100;

		std::atomic_bool g_waitSkipped{ false };

		void LogSummary(const ShaderCompileBatch& a_batch)
		{
			const auto level = a_batch.totalTasks >= kStartupBatchMinimum ?
			                       spdlog::level::info :
			                       spdlog::level::debug;
			L->log(
				level,
				"Shader compilation finished: {} variants, {} compiled, {} cache hits, "
				"{} failed, {:.1f} s",
				a_batch.totalTasks,
				a_batch.CompiledTasks(),
				a_batch.cacheHits,
				a_batch.failedTasks,
				std::chrono::duration<double>(a_batch.duration).count());
		}
	}

	namespace
	{
		void SkipShaderCompileWait()
		{
			g_waitSkipped.store(true, std::memory_order_release);
			SetNativeShaderCompileConcurrency(ShaderCompileConcurrency(false));
			L->info("Player skipped the shader wait; compiling in the background until the game closes");
		}

		// DearModdingUI reserves Escape, so the engine's own menu input delivers it.
		class SkipWaitHandler final : public RE::BSInputEventUser
		{
		public:
			bool ShouldHandleEvent(const RE::InputEvent* a_event) override
			{
				const auto* button = a_event ? a_event->As<RE::ButtonEvent>() : nullptr;
				return button && button->device == RE::INPUT_DEVICE::kKeyboard &&
				       button->GetBSButtonCode() == RE::BS_BUTTON_CODE::kEscape &&
				       button->QJustPressed() && ShaderCompileHoldsMainMenu();
			}
			void OnButtonEvent(const RE::ButtonEvent*) override { SkipShaderCompileWait(); }
		};

		void ListenForSkip(bool a_listen)
		{
			static SkipWaitHandler handler;
			auto* controls = RE::MenuControls::GetSingleton();
			if (!controls)
				return;
			if (a_listen)
				controls->RegisterHandler(&handler);
			else
				controls->UnregisterHandler(&handler);
		}

		// MainMenu keeps Continue/Load/New queued behind its spinner while false.
		struct GetCanLoad_Hook
		{
			static bool thunk()
			{
				// Menu advance runs on the main thread only.
				static std::optional<std::chrono::steady_clock::time_point> heldSince;
				if (ShaderCompileHoldsLoads()) {
					if (!heldSince) {
						heldSince = std::chrono::steady_clock::now();
						ListenForSkip(true);
						L->info("Deferring menu loads until shader compilation finishes");
					}
					return false;
				}
				if (heldSince) {
					ListenForSkip(false);
					L->info(
						"Releasing menu loads after {:.1f} s",
						std::chrono::duration<double>(std::chrono::steady_clock::now() - *heldSince).count());
					heldSince.reset();
				}
				return func();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		void OnTrackedMenu(render::TrackedMenu a_menu, bool a_opening)
		{
			if (a_menu == render::TrackedMenu::kMain)
				SetNativeShaderCompileConcurrency(ShaderCompileConcurrency(!a_opening));
		}
	}

	void InstallShaderCompileLoadGate()
	{
		if (!ShaderCompileBlocksPlay())
			return;
		render::AddMenuListener(&OnTrackedMenu);
		stl::detour_thunk<GetCanLoad_Hook>(RE::ID::Main::GetCanLoad);
		if (GetCanLoad_Hook::func.address() == 0)
			L->error("Hook failed on Main::GetCanLoad; loads will not wait for shaders");
		else
			L->info("Hook installed on Main::GetCanLoad at {:#x}", GetCanLoad_Hook::func.address());
	}

	void InstallShaderCompileSummaryLog()
	{
		AddShaderCompileBatchObserver(&LogSummary);
	}

	bool ShaderCompileBlocksPlay()
	{
		// An edit applies on the next launch, so one read serves the session.
		static const bool blocks = !settings::ParseCoreSection(
			settings::core::kShaderCache, feature_config::GetRoot(), "shader_cache")
		                                .backgroundCompilation;
		return blocks;
	}

	std::size_t ShaderCompileConcurrency(bool a_inGame)
	{
		if (a_inGame || !ShaderCompileBlocksPlay() || g_waitSkipped.load(std::memory_order_acquire))
			return std::max<std::size_t>(Util::GetPerformanceCoreCount() / 2, 1);
		// As upstream: leave the game two threads, or one on small CPUs.
		const std::size_t threads = std::thread::hardware_concurrency();
		const std::size_t reserved = threads <= 8 ? 1 : 2;
		return threads > reserved ? threads - reserved : 1;
	}

	bool ShaderCompileHoldsLoads()
	{
		// Quitting or a stopped batch fails open so the game never hangs.
		const auto* main = RE::Main::GetSingleton();
		if (!ShaderCompileBlocksPlay() || g_waitSkipped.load(std::memory_order_acquire) || (main && main->quitGame))
			return false;
		return BatchHoldsLoads(GetShaderCompileBatch());
	}

	bool ShaderCompileHoldsMainMenu()
	{
		return render::IsAnyMenuOpen({ render::TrackedMenu::kMain }) && ShaderCompileHoldsLoads();
	}

	void StopShaderCompileOnQuit() noexcept
	{
		const auto* main = RE::Main::GetSingleton();
		if (!main || !main->quitGame)
			return;
		static const bool stopped = [] {
			L->info("Game is quitting; stopping shader compilation");
			StopNativeShaderVariantCompilations();
			return true;
		}();
		(void)stopped;
	}
}
