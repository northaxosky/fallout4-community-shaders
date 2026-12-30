#include "World/Forms/FormField.h"

#include "RE/B/BGSReferenceEffect.h"
#include "RE/B/BGSShaderParticleGeometryData.h"
#include "RE/T/TESWeather.h"

namespace cs::forms
{
	namespace
	{
		using RE::TESWeather;
		using Row = Rows<TESWeather>;
		using Group = std::vector<FormField>;

		FormField Color(std::string a_key, std::string a_label, TESWeather::ColorTypes a_type)
		{
			return Row::Color({ std::move(a_key), std::move(a_label) }, [a_type](TESWeather& a_weather, std::size_t a_time) -> auto& { return a_weather.colorData[a_type][a_time]; });
		}

		Group AmbientRows()
		{
			using Index = RE::BGSDirectionalAmbientLightingColors::ColorIndex;
			const auto direction = [](std::string a_key, std::string a_label, Index a_index) {
				return Row::Color({ std::move(a_key), std::move(a_label) }, [a_index](TESWeather& a_weather, std::size_t a_time) -> auto& { return a_weather.directionalAmbientLightingColors[a_time].colorValues[std::to_underlying(a_index)]; });
			};
			return {
				Color("ambient", "Ambient", TESWeather::kAmbient),
				direction("ambient_x_pos", "Ambient X+", Index::kXPos),
				direction("ambient_x_neg", "Ambient X-", Index::kXNeg),
				direction("ambient_y_pos", "Ambient Y+", Index::kYPos),
				direction("ambient_y_neg", "Ambient Y-", Index::kYNeg),
				direction("ambient_z_pos", "Ambient Z+", Index::kZPos),
				direction("ambient_z_neg", "Ambient Z-", Index::kZNeg),
				direction("ambient_specular", "Ambient Specular", Index::kSpecularTint),
				Row::Number({ "ambient_fresnel", "Fresnel Power" }, [](TESWeather& a_weather, std::size_t a_time) -> auto& { return a_weather.directionalAmbientLightingColors[a_time].fresnelPower; }, { 0.0f, 10.0f }, { 0.0f })
			};
		}

		Group StarsRows()
		{
			return { Color("stars", "Stars", TESWeather::kStars) };
		}

		using Data = TESWeather::WeatherData;

		FormField Byte(std::string a_key, std::string a_label, Data a_index, std::string a_help, std::int64_t a_minimum = 0)
		{
			const settings::Range<std::int64_t> range{ a_minimum, 0xFF };
			return Row::Integer<std::uint8_t>({ std::move(a_key), std::move(a_label), std::move(a_help) }, [a_index](TESWeather& a_weather) -> auto& { return a_weather.weatherData[std::to_underlying(a_index)]; }, range, range);
		}

		constexpr auto kShareHelp = "0 to 255 for 0 to 100%.";
		constexpr auto kBeginHelp = "The point in the transition where it starts, 0 to 255.";
		constexpr auto kEndHelp = "The point in the transition where it ends, 0 to 255.";

		Group WindRows()
		{
			return {
				Byte("wind_speed", "Speed", Data::kWindSpeed, kShareHelp),
				Byte("wind_direction", "Direction", Data::kWindDir, "0 to 255 for a full turn."),
				Byte("wind_direction_range", "Direction Range", Data::kWindDirRange, "0 to 255 for up to half a turn."),
				Byte("wind_turbulence", "Turbulence", Data::kWindTurbulence, kShareHelp)
			};
		}

		Group TransitionRows()
		{
			return { Byte("transition", "Transition", Data::kTransDelta, "Picks a point between the game's shortest and longest transition, 0 to 255.") };
		}

		Group PrecipitationRows()
		{
			auto link = Row::Link({ "precipitation", "Precipitation" }, &TESWeather::precipitationData);
			link.refresh = Refresh::kParts;
			return {
				std::move(link),
				Byte("precipitation_begin", "Fade In", Data::kBeginPrecip, kBeginHelp),
				Byte("precipitation_end", "Fade Out", Data::kEndPrecip, kEndHelp)
			};
		}

		Group ThunderRows()
		{
			return {
				// Red, green and blue; the byte above them is kBeginEffect.
				Row::Color({ "lightning_color", "Lightning Color" }, [](TESWeather& a_weather) -> auto& { return reinterpret_cast<std::uint32_t&>(a_weather.weatherData[std::to_underlying(Data::kLightningR)]); }),
				Byte("thunder_begin", "Fade In", Data::kBeginThunder, kBeginHelp),
				Byte("thunder_end", "Fade Out", Data::kEndThunder, kEndHelp),
				// Sky::UpdateSound divides by it.
				Byte("thunder_frequency", "Interval", Data::kThunderFreq, "Lower is more often.", 1)
			};
		}

		Group VisualEffectRows()
		{
			auto link = Row::Link({ "visual_effect", "Visual Effect" }, &TESWeather::referenceEffect);
			link.refresh = Refresh::kParts;
			return {
				std::move(link),
				Byte("effect_begin", "Fade In", Data::kBeginEffect, kBeginHelp),
				Byte("effect_end", "Fade Out", Data::kEndEffect, kEndHelp)
			};
		}
	}

	const FormType& Weathers()
	{
		static const FormType type = [] {
			FormType weathers{ .section = "weathers", .name = "Weather", .formType = TESWeather::FORM_ID };
			AddGroup(weathers.fields, "Ambient", AmbientRows());
			AddGroup(weathers.fields, "Stars", StarsRows());
			AddGroup(weathers.fields, "Wind", WindRows());
			AddGroup(weathers.fields, "Transition", TransitionRows());
			AddGroup(weathers.fields, "Precipitation", PrecipitationRows());
			AddGroup(weathers.fields, "Thunder", ThunderRows());
			AddGroup(weathers.fields, "Visual Effect", VisualEffectRows());
			return weathers;
		}();
		return type;
	}
}
