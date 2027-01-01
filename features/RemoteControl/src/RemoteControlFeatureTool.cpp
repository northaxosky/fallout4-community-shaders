#include "RemoteControl.h"
#include "RemoteControlTools.h"

#include "Feature.h"
#include "Menu/Menu.h"
#include "Plugin.h"
#include "Settings/LiveSettings.h"
#include "Settings/SettingsJson.h"

#include <algorithm>
#include <exception>
#include <string>
#include <vector>

namespace cs::features::remote_control
{
	namespace
	{
		std::vector<std::string> DebugViewIds(const Feature& a_feature)
		{
			std::vector<std::string> ids;
			for (const auto& view : a_feature.GetDebugViews())
				ids.emplace_back(view.id);
			return ids;
		}

		Json DebugOverrides(Feature& a_feature)
		{
			Json overrides = Json::object();
			for (const auto& value : a_feature.GetDebugOverrides())
				overrides[std::string(value.id)] = value.Get() ? Json(*value.Get()) : Json();
			return overrides;
		}

		Json FeatureEntry(Feature& a_feature)
		{
			Json entry{
				{ "name", std::string(a_feature.GetDisplayName()) },
				{ "shortName", std::string(a_feature.GetName()) },
				{ "loaded", a_feature.IsLoaded() },
				{ "enabled", a_feature.IsSwitchedOn() },
				{ "effectiveEnabled", a_feature.IsLoaded() && a_feature.IsHealthy() && a_feature.IsEnabled() },
				{ "presetOnly", a_feature.IsPresetOnly() },
				{ "toggleable", a_feature.SupportsEnableToggle() },
				{ "version", Plugin::VERSION.string(".") },
				{ "category", a_feature.GetCategory() },
				{ "inMenu", a_feature.IsInMenu() },
			};
			const auto pending = a_feature.RestartPending();
			auto restartFields = Json::array();
			for (const auto& field : a_feature.GetSettingsSchema()) {
				if (field.timing != settings::ApplyTiming::kNextLaunch)
					continue;
				restartFields.push_back({ { "key", field.key },
					{ "label", field.description },
					{ "pending", std::ranges::find(pending, field.description) != pending.end() } });
			}
			if (!restartFields.empty())
				entry["restartFields"] = std::move(restartFields);
			if (const auto views = DebugViewIds(a_feature); !views.empty())
				entry["debugViews"] = views;
			if (auto overrides = DebugOverrides(a_feature); !overrides.empty())
				entry["debugOverrides"] = std::move(overrides);
			return entry;
		}

		Json List()
		{
			auto features = Json::array();
			for (auto* feature : FeatureManager::Get().GetRegisteredFeatures())
				features.push_back(FeatureEntry(*feature));
			return features;
		}

		Json Get(const std::string& a_shortName)
		{
			auto* feature = FindFeature(a_shortName, true);
			if (!feature)
				return Error("feature not found or not loaded", { { "shortName", a_shortName } });
			const auto snapshot = FeatureManager::Get().SnapshotLiveSettings(*feature);
			if (!snapshot)
				return Error("feature exposes no live settings", { { "shortName", a_shortName } });
			return settings::TomlToJson(*snapshot);
		}

		std::expected<Feature*, Json> FindHealthyFeature(std::string_view a_shortName)
		{
			auto* feature = FindFeature(a_shortName, true);
			if (!feature)
				return std::unexpected(Error("feature not found or not loaded", { { "shortName", std::string(a_shortName) } }));
			if (!feature->IsHealthy())
				return std::unexpected(Error("feature is degraded or failed", { { "shortName", std::string(a_shortName) } }));
			return feature;
		}

		Json Set(const std::string& a_shortName, const Json& a_settings)
		{
			auto parsed = ParseFeatureSettings(a_shortName, a_settings);
			if (!parsed)
				return std::move(parsed.error());
			auto& [feature, values] = *parsed;

			std::string error;
			if (!FeatureManager::Get().CommitLiveSettings(*feature, values, settings::Scope::kImmediate, settings::Persist::kNo, "RemoteControl::Set", error))
				return Error(std::move(error), { { "shortName", a_shortName } });
			return { { "action", "set" }, { "shortName", a_shortName }, { "applied", true } };
		}

		Json Reset(const std::string& a_shortName)
		{
			const auto feature = FindHealthyFeature(a_shortName);
			if (!feature)
				return feature.error();
			std::string error;
			try {
				if (!FeatureManager::Get().RestoreDefaults(**feature, error))
					return Error("reset failed", { { "shortName", a_shortName }, { "detail", error } });
			} catch (const std::exception& failure) {
				return Error("reset failed", { { "shortName", a_shortName }, { "detail", failure.what() } });
			}
			// Restoring saves; there is no live-only reset.
			return { { "action", "reset" }, { "shortName", a_shortName }, { "applied", true }, { "persisted", true } };
		}

		Json Toggle(const std::string& a_shortName, const Json& a_enabled)
		{
			auto* feature = FindFeature(a_shortName, false);
			if (!feature)
				return Error("unknown shortName", { { "shortName", a_shortName } });
			if (!feature->IsLoaded()) {
				return Error("feature is not loaded", { { "shortName", a_shortName },
														  { "hint", "turn on Load at Boot in the menu and restart" } });
			}
			if (!feature->SupportsEnableToggle())
				return Error("feature does not support toggling", { { "shortName", a_shortName } });
			if (!feature->IsHealthy())
				return Error("feature is degraded or failed", { { "shortName", a_shortName } });

			const bool enabled = a_enabled.is_boolean() ? a_enabled.get<bool>() : !feature->IsSwitchedOn();
			std::string error;
			if (!FeatureManager::Get().CommitLiveSettings(*feature, toml::table{ { "enabled", enabled } }, settings::Scope::kImmediate, settings::Persist::kNo, "RemoteControl::Toggle", error))
				return Error("toggle failed", { { "shortName", a_shortName }, { "detail", error } });
			auto* self = RemoteControl::GetSingleton();
			// Its own disable would otherwise be muted.
			self->EmitEvent("communityshaders.feature.changed",
				{ { "shortName", a_shortName }, { "enabled", enabled } },
				feature == self);
			return { { "action", "toggle" }, { "shortName", a_shortName }, { "enabled", enabled } };
		}

		Json DebugView(const std::string& a_shortName, const std::string& a_view)
		{
			auto* feature = FindFeature(a_shortName, true);
			if (!feature)
				return Error("feature not found or not loaded", { { "shortName", a_shortName } });
			const auto ids = DebugViewIds(*feature);
			if (!a_view.empty() && std::ranges::find(ids, a_view) == ids.end())
				return Error("unknown debug view", { { "shortName", a_shortName }, { "view", a_view }, { "validViews", ids } });
			Menu::Get().SelectDebugView(*feature, a_view);
			return { { "action", "debugView" }, { "shortName", a_shortName }, { "view", a_view } };
		}

		Json DebugOverride(const std::string& a_shortName, const Json& a_values)
		{
			auto* feature = FindFeature(a_shortName, true);
			if (!feature)
				return Error("feature not found or not loaded", { { "shortName", a_shortName } });
			const auto overrides = feature->GetDebugOverrides();
			for (const auto& [id, value] : a_values.items()) {
				const auto found = std::ranges::find(overrides, id, &FeatureDebugOverride::id);
				if (found == overrides.end())
					return Error("unknown debug override", { { "shortName", a_shortName }, { "override", id }, { "debugOverrides", DebugOverrides(*feature) } });
				if (!value.is_null() && (!value.is_number() || value.get<float>() < 0.0f || value.get<float>() > found->maximum))
					return Error("a debug override must be null or a number in range", { { "override", id }, { "maximum", found->maximum } });
			}
			for (auto& entry : overrides)
				if (const auto value = a_values.find(entry.id); value != a_values.end())
					entry.Set(value->is_null() ? std::nullopt : std::optional{ value->get<float>() });
			return { { "action", "debugOverride" }, { "shortName", a_shortName }, { "debugOverrides", DebugOverrides(*feature) } };
		}

		Json Handle(const Json& a_args)
		{
			const auto action = a_args.value("action", std::string("list"));
			if (action == "list")
				return OnFrame([] { return List(); });

			if (action != "get" && action != "set" && action != "reset" && action != "toggle" && action != "debugView" && action != "debugOverride")
				return Error("unknown action (list|get|set|reset|toggle|debugView|debugOverride)", { { "action", action } });
			const auto shortName = a_args.value("shortName", std::string{});
			if (shortName.empty())
				return Error("missing required parameter 'shortName'", { { "action", action } });

			if (action == "get")
				return OnFrame([shortName] { return Get(shortName); });
			if (action == "reset")
				return OnFrame([shortName] { return Reset(shortName); });
			if (action == "debugView") {
				const auto view = a_args.value("view", Json());
				if (!view.is_null() && !view.is_string())
					return Error("'view' must be a string");
				return OnFrame([shortName, view = view.is_string() ? view.get<std::string>() : std::string{}] { return DebugView(shortName, view); });
			}
			if (action == "debugOverride") {
				const auto overrides = a_args.value("overrides", Json::object());
				if (!overrides.is_object())
					return Error("'overrides' must be an object");
				return OnFrame([shortName, overrides] { return DebugOverride(shortName, overrides); });
			}
			if (action == "toggle") {
				const auto enabled = a_args.value("enabled", Json());
				if (!enabled.is_null() && !enabled.is_boolean())
					return Error("'enabled' must be a boolean");
				return OnFrame([shortName, enabled] { return Toggle(shortName, enabled); });
			}
			if (!a_args.contains("settings") || !a_args["settings"].is_object())
				return Error("missing required object parameter 'settings'");
			return OnFrame([shortName, values = a_args["settings"]] { return Set(shortName, values); });
		}
	}

	std::expected<FeatureSettings, Json> ParseFeatureSettings(std::string_view a_shortName, const Json& a_settings)
	{
		const auto shortName = std::string(a_shortName);
		const auto feature = FindHealthyFeature(shortName);
		if (!feature)
			return std::unexpected(feature.error());
		const auto snapshot = FeatureManager::Get().SnapshotLiveSettings(**feature);
		if (!snapshot)
			return std::unexpected(Error("feature exposes no live settings", { { "shortName", shortName } }));

		auto values = settings::JsonToToml(a_settings);
		if (!values)
			return std::unexpected(Error(values.error(), { { "shortName", shortName } }));
		const auto issues = settings::ClassifyKeys(*values, *snapshot, (*feature)->GetSettingsSchema());
		if (!issues.empty()) {
			Json refusal{ { "shortName", shortName } };
			if (!issues.restartOnly.empty())
				refusal["restartOnly"] = issues.restartOnly;
			if (!issues.unknown.empty())
				refusal["unknown"] = issues.unknown;
			return std::unexpected(Error(issues.restartOnly.empty() ? "unknown settings keys" : "restart-only settings cannot apply live", std::move(refusal)));
		}
		return FeatureSettings{ *feature, std::move(*values) };
	}

	const Tool kFeatureTool{
		"communityshaders.feature",
		R"({"description":"Community Shaders feature operations. Action-dispatched. list (default): every registered feature as {name,shortName,loaded,enabled,effectiveEnabled,presetOnly,toggleable,version,category,inMenu}. enabled is the user switch. effectiveEnabled accounts for load, health, preset control and suspension. presetOnly identifies dependencies loaded for a preset. Features with next-launch settings add restartFields:[{key,label,pending}]; features with debug views add debugViews:[id]; features with debug overrides add debugOverrides:{id:number|null}. get: params shortName; returns the live settings and the framework 'enabled' switch of a loaded feature as an object (settings that apply only at restart are omitted). set: params shortName, settings (object); applies live to a loaded feature and does NOT persist (use communityshaders.settings save); unknown keys and restart-only keys are refused with restartOnly/unknown lists and nothing is applied. reset: params shortName; the framework restore-defaults including 'enabled', which also saves. toggle: params shortName, enabled (boolean, optional; omit to flip); flips the framework 'enabled' switch of a loaded feature that supports it, live and not persisted; emits communityshaders.feature.changed. debugView: params shortName, view (string, optional; empty or omitted clears); selects one of the debug view ids that list reports as debugViews for a loaded feature, live and not persisted; a fullscreen view replaces any other feature's fullscreen view; unknown ids are refused with validViews. debugOverride: params shortName, overrides (object of id -> number from 0, or null to clear); pins values such as WetnessEffects wetness, puddleWetness and rain for this session, never persisted; all are validated before any is applied; returns {debugOverrides:{id:number|null}}.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["list","get","set","reset","toggle","debugView","debugOverride"]},"shortName":{"type":"string"},"view":{"type":"string"},"settings":{"type":"object"},"overrides":{"type":"object","additionalProperties":{"type":["number","null"]}},"enabled":{"type":"boolean"}}}})",
		&Handle
	};
}
