#include "RemoteControl.h"
#include "RemoteControlTools.h"

#include "Render/ShaderCacheClear.h"
#include "Render/ShaderReload.h"
#include "Render/ShaderVariantCompilation.h"

namespace cs::features::remote_control
{
	namespace
	{
		Json Clear(const std::string& a_action, engine::ShaderCacheScope a_scope)
		{
			const auto cleared = engine::ClearShaderCache(a_scope);
			if (!cleared.succeeded)
				return Error("failed to clear the shader cache", { { "action", a_action }, { "detail", cleared.error } });
			return { { "action", a_action }, { "done", true } };
		}

		Json Handle(const Json& a_args)
		{
			const auto action = a_args.value("action", std::string{});
			if (action == "clear")
				return OnFrame([action] { return Clear(action, engine::ShaderCacheScope::kMemory); });
			if (action == "deleteDisk")
				return OnFrame([action] { return Clear(action, engine::ShaderCacheScope::kMemoryAndDisk); });
			if (action == "reloadOnSave") {
				const auto enabled = a_args.value("enabled", Json());
				if (!enabled.is_null() && !enabled.is_boolean())
					return Error("'enabled' must be a boolean");
				return OnFrame([action, enabled]() -> Json {
					if (enabled.is_boolean())
						engine::SetReloadShadersOnSave(enabled.get<bool>());
					return { { "action", action }, { "enabled", engine::ReloadsShadersOnSave() } };
				});
			}
			return Error("unknown action (clear|deleteDisk|reloadOnSave)", { { "action", action } });
		}
	}

	void SubscribeShaderCacheEvents()
	{
		engine::AddShaderCompileBatchObserver([](const engine::ShaderCompileBatch& a_batch) {
			RemoteControl::GetSingleton()->EmitEvent("communityshaders.shaderRecompiled",
				{ { "completedTasks", a_batch.completedTasks },
					{ "failedTasks", a_batch.failedTasks },
					{ "totalTasks", a_batch.totalTasks },
					{ "durationMs", a_batch.duration.count() } });
		});
	}

	const Tool kShaderCacheTool{
		"communityshaders.shadercache",
		R"({"description":"Manage Community Shaders' compiled shader cache; returns {action,done:true} once applied at the next frame. clear: drop the in-memory compiled variants only; with the disk cache present they reload from it rather than recompile, so this does NOT guarantee a recompile. deleteDisk: delete the on-disk cache records AND drop the in-memory variants, forcing a full cold recompile (use for compile benchmarks). reloadOnSave: enabled (boolean, optional; omit to read) switches, for this session, recompiling shader files under Data/Shaders when they are saved; working shaders stay on screen until their replacement compiles, and a failed compile keeps them; returns {action,enabled}. Watch progress with communityshaders.inspect kind=shadercache and the communityshaders.shaderRecompiled event.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["clear","deleteDisk","reloadOnSave"]},"enabled":{"type":"boolean"}},"required":["action"]}})",
		&Handle
	};
}
