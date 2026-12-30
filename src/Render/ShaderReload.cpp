#include "Render/ShaderReload.h"

#include "Log.h"
#include "Menu/Menu.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FrameDispatcher.h"
#include "Render/ShaderInjection.h"
#include "Utils/CSUtil.h"
#include "Utils/PathUtf8.h"
#include "Utils/ReleaseWatcher.h"
#include "Utils/ShaderCache/ShaderCache.h"
#include "Utils/ShaderInclude.h"
#include "Utils/StringCompare.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <vector>

namespace cs::engine
{
	namespace
	{
		using namespace std::chrono_literals;

		auto* L = cs::log::Get("cs.shadercache");

		constexpr auto kScanInterval = 300ms;
		constexpr auto kFrameTimeout = 60s;
		constexpr GUID kTrackedShaderGuid = { 0x2f0c8b51, 0x6a3e, 0x4d1c, { 0xb7, 0x94, 0x1e, 0x5d, 0xc2, 0x08, 0x7f, 0x3a } };

		struct TrackedShader
		{
			shader_cache::ShaderRecipe recipe;
			sha256::Sha256Result contentDigest;
			winrt::com_ptr<ID3D11DeviceChild> replacement;
		};

		// Never call or release D3D under the mutex: releases report inside D3D.
		struct TrackedShaders
		{
			std::mutex mutex;
			std::unordered_map<ID3D11DeviceChild*, TrackedShader> live;
		};

		// Leaked: shaders are released after static destruction.
		TrackedShaders& Tracked()
		{
			static auto& tracked = *new TrackedShaders;
			return tracked;
		}

		// Swaps at bind time, so features keep the shader they compiled.
		template <class T>
		struct SetShaderHook
		{
			static void STDMETHODCALLTYPE thunk(ID3D11DeviceContext* a_this, T* a_shader, ID3D11ClassInstance* const* a_instances, UINT a_count)
			{
				winrt::com_ptr<ID3D11DeviceChild> replacement;
				if (a_shader) {
					auto& tracked = Tracked();
					const std::scoped_lock lock(tracked.mutex);
					if (const auto found = tracked.live.find(a_shader); found != tracked.live.end())
						replacement = found->second.replacement;
				}
				func(a_this, replacement ? static_cast<T*>(replacement.get()) : a_shader, a_instances, a_count);
			}
			static inline decltype(&thunk) func = nullptr;
		};

		void InstallSetShaderHooks()
		{
			auto* context = GetImmediateContext();
			if (SetShaderHook<ID3D11PixelShader>::func || !context)
				return;
			stl::detour_vfunc<9, SetShaderHook<ID3D11PixelShader>>(context);
			stl::detour_vfunc<11, SetShaderHook<ID3D11VertexShader>>(context);
			stl::detour_vfunc<69, SetShaderHook<ID3D11ComputeShader>>(context);
		}

		// Recompiles the edited feature shaders; the cache answers for the rest.
		ShaderVariantReload ReloadTrackedShaders()
		{
			auto& tracked = Tracked();
			std::vector<std::pair<ID3D11DeviceChild*, TrackedShader>> shaders;
			{
				const std::scoped_lock lock(tracked.mutex);
				shaders.assign(tracked.live.begin(), tracked.live.end());
			}
			ShaderVariantReload result;
			shader_cache::RevalidationContext revalidation;
			for (auto& [original, shader] : shaders) {
				const auto path = util::PathToUtf8(shader.recipe.source);
				auto outcome = shader_cache::LoadOrCompileShader(shader.recipe, { .revalidation = &revalidation });
				// Without a cache there is no digest, so every shader reloads.
				if (outcome.succeeded && outcome.contentDigest == shader.contentDigest && !sha256::Sha256IsZero(outcome.contentDigest))
					continue;
				winrt::com_ptr<ID3D11DeviceChild> replacement;
				if (outcome.succeeded) {
					ID3D11DeviceChild* created = nullptr;
					if (FAILED(util::CreateShaderChild(*util::GetD3DDevice(), shader.recipe.stage, outcome.bytecode, created)))
						outcome.error = std::format("{}: the device rejected the shader", path);
					replacement.attach(created);
				}
				if (!replacement) {
					L->error("Reload of '{}' failed; the last working shader stays:\n{}", path, outcome.error);
					++result.failed;
					if (result.error.empty())
						result.error = outcome.error;
					continue;
				}
				render::annotation::SetName(replacement.get(), path + " (reloaded)");
				const std::scoped_lock lock(tracked.mutex);
				const auto found = tracked.live.find(original);
				if (found == tracked.live.end())
					continue;
				found->second.contentDigest = outcome.contentDigest;
				// The old one is released with the snapshot, outside the lock.
				std::swap(found->second.replacement, replacement);
				shader.replacement = std::move(replacement);
				++result.replaced;
			}
			return result;
		}

		template <class T>
		T OnFrame(std::function<T()> a_task)
		{
			auto result = render::GetFrameDispatcher().RunOnFrame<T>(std::move(a_task), kFrameTimeout);
			if (!result)
				throw std::runtime_error(result.error());
			return std::move(*result);
		}

		// The compiler's "file(line,column): error" line.
		std::string_view FirstError(std::string_view a_error)
		{
			for (const auto line : a_error | std::views::split('\n')) {
				if (const std::string_view text(line); text.contains(": error"))
					return text;
			}
			return a_error.substr(0, a_error.find('\n'));
		}

		void Report(const ShaderVariantReload& a_features, const ShaderVariantReload& a_stock)
		{
			const auto summary = std::format("{} feature and {} game shaders reloaded", a_features.replaced, a_stock.replaced);
			const auto failed = a_features.failed + a_stock.failed;
			if (failed == 0) {
				L->info("{}", summary);
				Menu::ShowToast(summary, 3.0);
				return;
			}
			const auto error = FirstError(a_features.error.empty() ? a_stock.error : a_features.error);
			L->error("{}, {} failed and keep the last working shader: {}", summary, failed, error);
			Menu::ShowToast(std::format("{} shaders failed to reload: {}", failed, error), 10.0, DMUI_STATUS_SEVERITY_ERROR);
		}

		void Reload(const std::set<std::filesystem::path>& a_edited)
		{
			util::ForgetFailedShaders();
			const auto features = ReloadTrackedShaders();
			// An include can reach any game shader; a root source is only its own.
			const bool include = std::ranges::any_of(a_edited, [](const auto& a_path) { return a_path.extension() != ".hlsl"; });
			OnFrame<bool>([&] {
				InstallSetShaderHooks();
				BeginShaderVariantReload([&](const std::filesystem::path& a_source) {
					return include || std::ranges::any_of(a_edited, [&](const auto& a_path) { return util::EqualsIgnoreCase(a_path.string(), a_source.string()); });
				});
				return true;
			});
			while (!OnFrame<bool>([&] {
				const auto stock = FinishShaderVariantReload();
				if (stock)
					Report(features, *stock);
				return stock.has_value();
			}))
				std::this_thread::sleep_for(kScanInterval);
		}

		// Updates a_known; true when a file is new or was written since.
		bool FindEdits(std::map<std::filesystem::path, std::filesystem::file_time_type>& a_known, std::set<std::filesystem::path>& a_edited)
		{
			bool found = false;
			const std::filesystem::path root(util::kDefaultShaderRoot);
			std::error_code error;
			for (std::filesystem::recursive_directory_iterator entry(root, error), end; !error && entry != end; entry.increment(error)) {
				const auto extension = entry->path().extension();
				if (extension != ".hlsl" && extension != ".hlsli")
					continue;
				std::error_code timeError;
				const auto written = entry->last_write_time(timeError);
				if (timeError)
					continue;
				auto relative = entry->path().lexically_relative(root);
				const auto [known, added] = a_known.try_emplace(relative, written);
				if (added || std::exchange(known->second, written) != written) {
					a_edited.insert(std::move(relative));
					found = true;
				}
			}
			return found;
		}

		std::atomic<bool> g_enabled{ false };

		// MO2's virtual folder sends no change notices, so poll write times.
		void Watch()
		{
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
			std::map<std::filesystem::path, std::filesystem::file_time_type> known;
			std::set<std::filesystem::path> edited;
			for (bool watching = false;; watching = g_enabled.load(std::memory_order_acquire)) {
				try {
					if (!watching) {
						g_enabled.wait(false, std::memory_order_acquire);
						known.clear();
						FindEdits(known, edited);
						edited.clear();
					}
					std::this_thread::sleep_for(kScanInterval);
					// One quiet scan first, so files saved in a row reload once.
					if (FindEdits(known, edited) || edited.empty())
						continue;
					Reload(edited);
					edited.clear();
				} catch (const std::exception& e) {
					L->error("Shader reload failed, retrying: {}", e.what());
				}
			}
		}
	}

	void SetReloadShadersOnSave(bool a_enabled)
	{
		static bool started = false;
		if (g_enabled.exchange(a_enabled, std::memory_order_acq_rel) == a_enabled)
			return;
		L->info("Reload shaders on save: {}", a_enabled ? "on" : "off");
		if (!std::exchange(started, true))
			std::thread(&Watch).detach();
		else
			g_enabled.notify_all();
	}

	bool ReloadsShadersOnSave() noexcept
	{
		return g_enabled.load(std::memory_order_acquire);
	}

	void TrackCompiledShader(ID3D11DeviceChild& a_shader, const shader_cache::ShaderRecipe& a_recipe, const sha256::Sha256Result& a_contentDigest)
	{
		auto* shader = &a_shader;
		const bool watched = util::ReleaseWatcher::Attach(a_shader, kTrackedShaderGuid, [shader] {
			auto& tracked = Tracked();
			decltype(tracked.live)::node_type released;
			const std::scoped_lock lock(tracked.mutex);
			released = tracked.live.extract(shader);
		});
		if (!watched)
			return;
		auto& tracked = Tracked();
		const std::scoped_lock lock(tracked.mutex);
		tracked.live.insert_or_assign(shader, TrackedShader{ .recipe = a_recipe, .contentDigest = a_contentDigest });
	}
}
