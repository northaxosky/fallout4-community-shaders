#pragma once

#include "PostProcessingSettings.h"
#include "World/WeatherVariableRegistry.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace cs::features::post_processing
{
	// Use the editor's numeric and colour controls. Other arrays still work in scene files.
	template <class T>
	inline constexpr bool kWeatherValue = std::same_as<T, float> || std::same_as<T, settings::Float3> || std::same_as<T, settings::Color4>;

	inline constexpr auto kWeatherVariables = kSchema.Apply([]<class... Field>(const Field&... fields) {
		constexpr auto count = (0u + ... + unsigned(kWeatherValue<typename Field::ValueType>));
		std::array<std::string_view, count> keys{};
		std::size_t index = 0;
		((kWeatherValue<typename Field::ValueType> ? void(keys[index++] = fields.key) : void()), ...);
		return keys;
	});

	using WeatherGrades = weather::VariableRegistry<std::remove_cv_t<decltype(kSchema)>>;

	struct SceneContext
	{
		// Sky resolves overlapping regions. Some exterior cells have a list before Sky has a winner.
		template <class Region, class Cell>
		static const Region* SelectRegion(const Region* active, Cell& cell)
		{
			if (active)
				return active;
			if (auto* regions = cell.GetRegionList(false))
				for (const auto* entry : *regions)
					if (entry)
						return entry;
			return nullptr;
		}

		struct Place
		{
			std::uint32_t world{}, cell{}, region{};

			bool WalkedFrom(const Place& previous) const
			{
				return world && world == previous.world && cell && previous.cell &&
				       (cell != previous.cell || region != previous.region);
			}
		};
		Place place;
		bool interior{};
		std::string weather, previous;
		float weight = 1, hour = 12;
		std::array<float, 6> starts{ 5, 7.5f, 10, 16, 18.5f, 21 };
		std::vector<std::string> locations;
	};

	class SceneLayers
	{
		struct Change
		{
			std::string_view key;
			std::optional<float> duration;
			std::function<void(Settings&, const Settings&, float)> mix;
		};
		struct Layer
		{
			Settings values;
			std::vector<Change> changes;
			std::vector<std::string_view> paused;
			void Fill(const Layer& fallback)
			{
				for (const auto& change : fallback.changes) {
					if (!std::ranges::contains(paused, change.key) && std::ranges::find(changes, change.key, &Change::key) == changes.end()) {
						change.mix(values, fallback.values, 1);
						changes.push_back(change);
					}
				}
				for (const auto key : fallback.paused)
					if (!std::ranges::contains(paused, key))
						paused.push_back(key);
			}

			void Apply(Settings& result) const
			{
				for (const auto& change : changes)
					change.mix(result, values, 1);
			}
		};
		using Periods = std::array<Layer, 7>;

		static Layer ParseLayer(const toml::table& table, bool continuous)
		{
			Layer result;
			const auto* overrides = table.get("entryTransitions");
			const auto* durations = overrides ? overrides->as_table() : nullptr;
			if (overrides && (!durations || continuous))
				throw std::runtime_error("Expected a location entryTransitions table");
			const auto* paused = table["paused"].as_table();
			std::size_t resolved = 0;
			const auto field = [&](const auto& f) {
				if (paused && (*paused)[f.key].value_or(false))
					result.paused.push_back(f.key);
				if (!table.contains(f.key))
					return;
				using T = typename std::remove_cvref_t<decltype(f)>::ValueType;
				constexpr bool array = requires(T value) { { value[0] } -> std::same_as<float&>; };
				if (continuous && !(array || std::same_as<T, float>))
					throw std::runtime_error(std::format("{} cannot interpolate", f.key));
				std::string error;
				if (!f.Read(table, result.values, error))
					throw std::runtime_error(error);
				std::optional<float> duration;
				if (durations && durations->contains(f.key)) {
					duration = durations->get(f.key)->template value<float>();
					if (!(array || std::same_as<T, float>) || !duration || !std::isfinite(*duration) || *duration < 0 || *duration > 300)
						throw std::runtime_error(std::format("Invalid transition for {}", f.key));
					++resolved;
				}
				result.changes.push_back({ f.key, duration, [member = f.member](Settings& dst, const Settings& src, float amount) {
											  auto& value = dst.*member;
											  const auto& next = src.*member;
											  if (amount >= 1)
												  value = next;
											  else if constexpr (std::same_as<T, float>)
												  value = std::lerp(value, next, amount);
											  else if constexpr (array) {
												  for (std::size_t i = 0; i < value.size(); ++i)
													  value[i] = std::lerp(value[i], next[i], amount);
											  } else
												  value = next;
										  } });
			};
			kSchema.Apply([&](const auto&... fields) { (field(fields), ...); });
			if (result.changes.size() + (durations ? 1 : 0) + (paused ? 1 : 0) != table.size() ||
				(durations && resolved != durations->size()) || (paused && result.paused.size() != paused->size()))
				throw std::runtime_error("Unknown Post Processing scene field");
			// Keep the authored value on disk and block this field from lower-priority files.
			std::erase_if(result.changes, [&](const Change& item) { return std::ranges::contains(result.paused, item.key); });
			return result;
		}

		static const toml::table& Table(const toml::node& node)
		{
			if (const auto* table = node.as_table())
				return *table;
			throw std::runtime_error("Expected a Post Processing scene table");
		}

		static Periods ParsePeriods(const toml::table& table, bool continuous)
		{
			Periods result;
			auto flat = table;
			for (std::size_t i = 0; i < names.size(); ++i)
				if (const auto* period = table.get(names[i])) {
					result[i] = ParseLayer(Table(*period), true);
					flat.erase(names[i]);
				}
			result.back() = ParseLayer(flat, continuous);
			return result;
		}

		float Ease(float f) const
		{
			const float x = std::clamp(f, 0.f, 1.f);
			return std::lerp(x, x * x * x * (x * (x * 6 - 15) + 10), ease);
		}

		std::pair<unsigned, float> Period(const SceneContext& c) const
		{
			constexpr std::array shift{ .5f, 0.f, -.5f, .5f, 0.f, -.5f };
			auto starts = c.starts;
			float width = hours;
			for (unsigned i = 0; i < 6; ++i) {
				const float length = (i == 5 ? starts[0] + 24 : starts[i + 1]) - starts[i];
				const float needed = 1 + shift[i] - shift[(i + 1) % 6];
				if (needed > 0)
					width = std::min(width, length / needed);
			}
			for (unsigned i = 0; i < 6; ++i)
				starts[i] += shift[i] * width;
			float hour = c.hour - .5f * width;
			if (hour < starts[0])
				hour += 24;
			for (unsigned i = 0; i < 6; ++i) {
				const float left = (i == 5 ? starts[0] + 24 : starts[i + 1]) - hour;
				if (left > 0)
					return { i, left >= width ? 0.f : 1 - Ease(left / width) };
			}
			return { 0u, 0.f };
		}

		using Fields = std::map<std::string_view, const Change*>;
		static void Collect(Fields& fields, const Layer& layer)
		{
			for (const auto& change : layer.changes)
				fields[change.key] = &change;
		}

		static void Blend(Settings& from, const Settings& to, const Fields& fields, float weight)
		{
			for (const auto& [_, change] : fields)
				change->mix(from, to, weight);
		}

		Settings ResolvePeriods(const Settings& base, const std::vector<const Periods*>& layers, unsigned index, float weight, Fields& fields) const
		{
			Settings from = base, to = base;
			// Seed the lower layer before time and weather overrides. Location layers receive the blended result.
			const bool pack = base.skyrim_scenes && !layers.empty() && layers.front() == &time;
			if (pack) {
				from.AdaptationRange = base.*kPeriodRanges[index];
				to.AdaptationRange = base.*kPeriodRanges[(index + 1) % kPeriodRanges.size()];
			}
			for (const auto* layer : layers) {
				const auto& a = (*layer)[index];
				const auto& b = (*layer)[(index + 1) % 6];
				layer->back().Apply(from);
				layer->back().Apply(to);
				a.Apply(from);
				b.Apply(to);
				Collect(fields, layer->back());
				Collect(fields, a);
				Collect(fields, b);
			}
			// A field present in either authored endpoint is interpolated by Blend below.
			if (pack && !fields.contains("AdaptationRange"))
				for (std::size_t i = 0; i < from.AdaptationRange.size(); ++i)
					from.AdaptationRange[i] = std::lerp(from.AdaptationRange[i], to.AdaptationRange[i], weight);
			Blend(from, to, fields, weight);
			return from;
		}

		std::map<std::string, Layer, std::less<>> editor;
		std::string priorWeather, lastWeather;
		Layer interior;
		Periods time;
		std::map<std::string, Periods, std::less<>> rules;
		float hours = 1, ease = 1, seconds = 5;
		std::optional<Settings> last;
		SceneContext::Place previousPlace;
		Settings source;
		struct Transition
		{
			const Change* change;
			float seconds, elapsed;
		};
		Fields active;
		std::map<std::string_view, Transition> transitioning;

		void Fill(const SceneLayers& fallback)
		{
			interior.Fill(fallback.interior);
			for (std::size_t i = 0; i < time.size(); ++i)
				time[i].Fill(fallback.time[i]);
			for (const auto& [key, periods] : fallback.rules) {
				auto& target = rules[key];
				for (std::size_t i = 0; i < periods.size(); ++i)
					target[i].Fill(periods[i]);
			}
		}

	public:
		static constexpr auto names = kScenePeriods;
		static std::unique_ptr<SceneLayers> Load(const std::filesystem::path& directory)
		{
			const auto user = directory / "Scenes.toml";
			auto layers = std::make_unique<SceneLayers>(std::filesystem::exists(user) ? toml::parse_file(user.string()) : toml::table{});
			const auto edits = directory / "Editor.toml";
			if (std::filesystem::exists(edits)) {
				auto next = std::make_unique<SceneLayers>(toml::parse_file(edits.string()));
				next->hours = layers->hours;
				next->ease = layers->ease;
				next->seconds = layers->seconds;
				next->Fill(*layers);
				layers.swap(next);
			}
			const auto folder = directory / "Scenes";
			if (std::filesystem::exists(folder)) {
				std::vector<std::filesystem::path> files;
				for (const auto& entry : std::filesystem::directory_iterator(folder))
					if (entry.is_regular_file() && entry.path().extension() == ".toml")
						files.push_back(entry.path());
				std::ranges::sort(files);
				// User entries win. Among distributed files the first setting for a period wins.
				for (const auto& file : files) {
					try {
						const auto table = toml::parse_file(file.string());
						if (table.contains("periodTransitionHours") || table.contains("transitionEase") || table.contains("locationTransitionSeconds"))
							throw std::runtime_error("Global transitions belong in Scenes.toml");
						layers->Fill(SceneLayers(table));
					} catch (const std::exception& error) {
						throw std::runtime_error(std::format("{} {}", file.filename().string(), error.what()));
					}
				}
			}
			return layers;
		}

		void SetWeather(const toml::table& profiles)
		{
			decltype(editor) next;
			for (const auto& [key, node] : profiles) {
				auto values = Table(node);
				if (values[weather::kEnabledKey].value_or(false)) {
					values.erase(weather::kEnabledKey);
					next.emplace(key.str(), ParseLayer(values, true));
				}
			}
			editor.swap(next);
		}

		bool HasRules(std::string_view prefix) const
		{
			const auto it = rules.lower_bound(prefix);
			return it != rules.end() && it->first.starts_with(prefix);
		}

		bool Empty() const
		{
			return rules.empty() && editor.empty() && interior.changes.empty() &&
			       std::ranges::all_of(time, [](const Layer& layer) { return layer.changes.empty(); });
		}

		explicit SceneLayers(const toml::table& config)
		{
			for (const auto& [key, node] : config) {
				const auto name = key.str();
				if (name == "interior")
					interior = ParseLayer(Table(node), false);
				else if (name == "time")
					time = ParsePeriods(Table(node), true);
				else if (name == "weather" || name == "world" || name == "type" || name == "region" || name == "location" || name == "cell" || name == "image") {
					for (const auto& [id, group] : Table(node)) {
						auto label = std::string(id.str());
						for (char& ch : label)
							if (ch >= 'A' && ch <= 'Z')
								ch += 'a' - 'A';
						if (!rules.emplace(std::format("{}/{}", name, label), ParsePeriods(Table(group), name == "weather")).second)
							throw std::runtime_error("Duplicate scene key");
					}
				} else {
					const auto number = node.value<float>();
					if (!number || !std::isfinite(*number))
						throw std::runtime_error("Invalid scene transition value");
					if (name == "periodTransitionHours")
						hours = std::clamp(*number, 0.f, 2.f);
					else if (name == "transitionEase")
						ease = std::clamp(*number, 0.f, 1.f);
					else if (name == "locationTransitionSeconds")
						seconds = std::clamp(*number, 0.f, 300.f);
					else
						throw std::runtime_error("Unknown scene section");
				}
			}
		}

		void Reset()
		{
			priorWeather.clear();
			lastWeather.clear();
			last.reset();
			previousPlace = {};
			active.clear();
			transitioning.clear();
		}

		const Settings& Resolve(const Settings& base, const SceneContext& context, float dt, bool previewBase = false)
		{
			if (previewBase) {
				Reset();
				return base;
			}
			const auto [index, weight] = Period(context);
			Settings result = base;
			if (context.interior) {
				priorWeather.clear();
				lastWeather.clear();
				if (base.skyrim_scenes) {
					result.Threshold = base.InteriorBloomThreshold;
					result.ThresholdEV = base.InteriorFlareThreshold;
				}
				interior.Apply(result);
			} else if (base.skyrim_scenes && Empty()) {
				// No authored overrides. Avoid the weather lookup and extra full settings copies.
				priorWeather.clear();
				lastWeather.clear();
				const auto& from = base.*kPeriodRanges[index];
				const auto& to = base.*kPeriodRanges[(index + 1) % kPeriodRanges.size()];
				for (std::size_t i = 0; i < from.size(); ++i)
					result.AdaptationRange[i] = std::lerp(from[i], to[i], weight);
			} else {
				// Sky can drop lastWeather before the current blend has reached one.
				if (base.skyrim_scenes) {
					// Match Skyrim's GetEffectivePreviousWeatherId. Never promote a partial transition.
					if (context.weight >= 1) {
						if (!context.weather.empty())
							priorWeather = context.weather;
					} else if (!context.previous.empty()) {
						priorWeather = context.previous;
					}
				} else {
					if (context.weight >= 1)
						priorWeather.clear();
					else if (!context.previous.empty())
						priorWeather = context.previous;
					else if (lastWeather != context.weather)
						priorWeather = lastWeather;
					lastWeather = context.weather;
				}
				Fields fields;
				const auto weather = [&](const std::string& id) {
					std::vector<const Periods*> layers{ &time };
					if (const auto it = rules.find("weather/" + id); it != rules.end())
						layers.push_back(&it->second);
					auto grade = ResolvePeriods(base, layers, index, weight, fields);
					if (const auto it = editor.find(id); it != editor.end()) {
						it->second.Apply(grade);
						Collect(fields, it->second);
					}
					return grade;
				};
				if (base.skyrim_scenes && context.weather.empty()) {
					result = ResolvePeriods(base, { &time }, index, weight, fields);
				} else if (context.weight >= 1 || (!base.skyrim_scenes && priorWeather.empty())) {
					result = weather(context.weather);
				} else {
					// A partial transition after a load can have no known previous weather.
					result = priorWeather.empty() ? ResolvePeriods(base, { &time }, index, weight, fields) : weather(priorWeather);
					const auto next = weather(context.weather);
					const auto progress = std::clamp(context.weight, 0.f, 1.f);
					Blend(result, next, fields, base.ease_weather ? Ease(progress) : progress);
				}
			}
			Fields fields;
			std::vector<const Periods*> layers;
			for (const auto& key : context.locations)
				if (const auto it = rules.find(key); it != rules.end()) {
					layers.push_back(&it->second);
				}
			if (!layers.empty())
				result = ResolvePeriods(result, layers, index, weight, fields);
			// Period changes already interpolate. Only walking across an exterior boundary starts an entry blend.
			const auto place = context.interior ? SceneContext::Place{} : context.place;
			if (!place.cell || place.world != previousPlace.world)
				transitioning.clear();
			if (last && place.WalkedFrom(previousPlace) && active != fields) {
				// Retarget only changed entries. Reversals start at the last displayed value.
				const auto begin = [&](const Change* change, float duration) {
					change->mix(source, *last, 1);
					transitioning[change->key] = { change, duration, 0 };
				};
				for (const auto& [key, change] : active)
					if (!fields.contains(key))
						begin(change, seconds);
				for (const auto& [key, change] : fields)
					if (const auto it = active.find(key); it == active.end() || it->second != change)
						begin(change, change->duration.value_or(seconds));
			}
			if (!transitioning.empty()) {
				auto start = source;
				for (auto it = transitioning.begin(); it != transitioning.end();) {
					auto& t = it->second;
					if (std::isfinite(dt) && dt > 0)
						t.elapsed += dt;
					if (t.elapsed >= t.seconds) {
						it = transitioning.erase(it);
						continue;
					}
					t.change->mix(start, result, Ease(t.elapsed / t.seconds));
					t.change->mix(result, start, 1);
					++it;
				}
			}
			previousPlace = place;
			active = std::move(fields);
			Normalize(result);
			last = std::move(result);
			return *last;
		}
	};
}
