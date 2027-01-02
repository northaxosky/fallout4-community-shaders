#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>
#include <toml++/toml.hpp>

namespace DevBenchAPI
{
	struct IDevBenchInterface001;
}

namespace cs
{
	class Feature;
}

namespace cs::features::remote_control
{
	using Json = nlohmann::json;

	using ToolHandler = Json (*)(const Json& a_args);

	struct Tool
	{
		const char* name;
		const char* descriptor;
		ToolHandler handler;
	};

	extern const Tool kFeatureTool;
	extern const Tool kInspectTool;
	extern const Tool kShaderCacheTool;
	extern const Tool kSettingsTool;
	extern const Tool kCaptureTool;
	extern const Tool kPerfTool;
	extern const Tool kNvPerfTool;
	extern const Tool kFramesTool;
	extern const Tool kDevFlagsTool;

	void SubscribeShaderCacheEvents();
	void SubscribeCaptureEvents();
	void SubscribeNvPerfEvents();

	void DrawNvPerfPanel();

	std::vector<std::string_view> RegisterTools(DevBenchAPI::IDevBenchInterface001& a_host);

	struct Request
	{
		std::string_view tool;
		std::chrono::steady_clock::time_point time;
	};
	// Any thread; empty until a client calls a tool.
	[[nodiscard]] std::optional<Request> LastRequest();

	[[nodiscard]] Feature* FindFeature(std::string_view a_shortName, bool a_loadedOnly);
	[[nodiscard]] Json Error(std::string a_message, Json a_details = Json::object());
	[[nodiscard]] Json OnFrame(std::function<Json()> a_task);

	struct FeatureSettings
	{
		Feature* feature{};
		toml::table values;
	};

	// A loaded, healthy feature's validated live settings object, or the refusal.
	[[nodiscard]] std::expected<FeatureSettings, Json> ParseFeatureSettings(std::string_view a_shortName, const Json& a_settings);
}
