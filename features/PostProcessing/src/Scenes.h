#pragma once

#include "SceneEdits.h"

#include <atomic>
#include <memory>

namespace cs::features::post_processing
{
	class Scenes
	{
	public:
		void DrawEditor(const Settings& base);
		void Reload() noexcept { reload = true; }
		WeatherGrades profiles{ kSchema, kWeatherVariables };
		std::atomic_bool previewBase{};
		std::atomic_bool loadError{};
		const Settings& Resolve(const Settings& base) noexcept;

	private:
		void DrawFields(const Settings& base);

		struct Panel
		{
			toml::table document;
			std::vector<std::string> targets;
			std::string target, period, message;
			std::string category, search;
			SceneEdits::Address source;
			SceneEdits::Targets targetsToCopy;
			std::string sourceLabel;
			bool replace{};
			std::vector<std::pair<std::string, std::string>> forms;
			std::size_t field{};
			std::optional<settings::Value> value;
			bool custom{};
			float seconds{};
		} panel;
		std::unique_ptr<SceneLayers> layers;
		std::atomic_bool reload{ true };
		std::optional<unsigned> frame;
		std::uint64_t revision{};
		const Settings* current{};
	};
}
