#include "Preset.h"

#include <Windows.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace cs::features::effects
{
	namespace fs = std::filesystem;

	namespace
	{
		std::string Lower(std::string a_text)
		{
			for (auto& c : a_text)
				if (c >= 'A' && c <= 'Z')
					c += 'a' - 'A';
			return a_text;
		}

		std::string Trim(std::string a_text)
		{
			constexpr auto spaces = " \r\n\t";
			a_text.erase(a_text.find_last_not_of(spaces) + 1);
			a_text.erase(0, a_text.find_first_not_of(spaces));
			return a_text;
		}

		std::array<float, 3> ReadFilter(std::string text, std::array<float, 3> fallback)
		{
			std::replace(text.begin(), text.end(), ',', ' ');
			std::istringstream input(text);
			std::array<float, 3> rgb{};
			for (auto& channel : rgb)
				if (!(input >> channel) || !std::isfinite(channel))
					return fallback;
			return (input >> std::ws).eof() ? rgb : fallback;
		}

		std::string NormaliseKey(std::string a_key)
		{
			std::string result;
			for (char c : Lower(Trim(std::move(a_key)))) {
				if (c == '.')
					while (!result.empty() && (result.back() == ' ' || result.back() == '\t'))
						result.pop_back();
				if ((c != ' ' && c != '\t') || result.empty() || result.back() != '.')
					result += c;
			}
			return result;
		}

		// Keep the FE prefix and light index when matching numeric ENB IDs.
		// FE040CB5 and 00040CB5 otherwise select the same weather.
		constexpr std::uint32_t PresetID(std::uint32_t a_id)
		{
			return (a_id >> 24) == 0xFE ? a_id : a_id & 0xFFFFFF;
		}

		unsigned ParseID(std::string_view a_value, int a_base, unsigned a_invalid = 0)
		{
			if (a_base == 16 && a_value.starts_with("0x"))
				a_value.remove_prefix(2);
			unsigned id{};
			const auto end = a_value.data() + a_value.size();
			const auto result = std::from_chars(a_value.data(), end, id, a_base);
			return result.ec == std::errc{} && result.ptr == end ? id : a_invalid;
		}
	}

	Ini::Ini(const fs::path& a_path)
	{
		std::ifstream file(a_path);
		if (!file && fs::exists(a_path))
			throw std::runtime_error("Could not open " + a_path.generic_string());
		std::string section;
		for (std::string line; std::getline(file, line);) {
			if (line.starts_with("\xEF\xBB\xBF"))
				line.erase(0, 3);
			const auto comment = line.find("//");
			if (comment != line.npos && (comment == 0 || line[comment - 1] == ' ' || line[comment - 1] == '\t'))
				line.erase(comment);
			line = Trim(line.substr(0, line.find(';')));
			if (line.empty() || line.starts_with('#') || line.starts_with("//"))
				continue;
			if (line.front() == '[' && line.back() == ']') {
				section = Lower(Trim(line.substr(1, line.size() - 2)));
			} else if (const auto pos = line.find('='); pos != std::string::npos) {
				auto value = Trim(line.substr(pos + 1));
				if (value.size() > 1 && (value.front() == '"' || value.front() == '\'') && value.front() == value.back())
					value = Trim(value.substr(1, value.size() - 2));
				sections[section][NormaliseKey(line.substr(0, pos))] = std::move(value);
			}
		}
		if (file.bad())
			throw std::runtime_error("Could not read " + a_path.generic_string());
	}

	std::string Ini::Get(std::string a_section, std::string a_key) const
	{
		const auto section = sections.find(Lower(std::move(a_section)));
		if (section == sections.end())
			return {};
		const auto value = section->second.find(NormaliseKey(std::move(a_key)));
		return value != section->second.end() ? value->second : std::string{};
	}

	void Ini::Set(std::string a_section, std::string a_key, std::string a_value)
	{
		a_section = Lower(Trim(std::move(a_section)));
		a_key = NormaliseKey(std::move(a_key));
		if (a_section.empty() || a_key.empty() || a_section.find_first_of("[];\r\n") != std::string::npos ||
			a_key.find_first_of("=;\r\n") != std::string::npos || a_key.starts_with('#') || a_key.starts_with("//") ||
			a_value.find_first_of(";\r\n") != std::string::npos)
			throw std::runtime_error("Invalid preset override key or value.");
		sections[a_section][a_key] = std::move(a_value);
	}

	void Ini::Merge(const Ini& a_changes)
	{
		for (const auto& [section, entries] : a_changes.sections)
			for (const auto& [key, value] : entries)
				sections[section][key] = value;
	}

	bool Ini::Active() const
	{
		return Flag("GLOBAL", "UseEffect") && !Flag("EFFECT", "UseOriginalPostProcessing");
	}

	void Ini::Save(const fs::path& a_path) const
	{
		if (a_path.empty())
			throw std::runtime_error("The F4SE user folder is unavailable.");
		fs::create_directories(a_path.parent_path());
		// Commit one preset at a time. A failed write must leave the last good file intact.
		const auto temp = fs::path(a_path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp");
		try {
			std::ofstream out;
			out.exceptions(std::ios::badbit | std::ios::failbit);
			out.open(temp, std::ios::binary | std::ios::trunc);
			for (const auto& [section, entries] : sections) {
				out << '[' << section << "]\r\n";
				for (const auto& [key, value] : entries)
					out << key << '=' << value << "\r\n";
			}
			out.close();
			if (!MoveFileExW(temp.c_str(), a_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Saving preset overrides");
		} catch (...) {
			std::error_code ec;
			fs::remove(temp, ec);
			throw;
		}
	}

	std::optional<bool> Ini::ParseFlag(const std::string& a_value)
	{
		const auto value = Lower(a_value);
		if (value == "true" || value == "1" || value == "yes" || value == "on")
			return true;
		if (value == "false" || value == "0" || value == "no" || value == "off")
			return false;
		return std::nullopt;
	}

	bool Ini::Flag(std::string a_section, std::string a_key, bool a_default) const
	{
		return ParseFlag(Get(std::move(a_section), std::move(a_key))).value_or(a_default);
	}

	int Ini::Integer(std::string a_section, std::string a_key, int a_default) const
	{
		const auto value = Get(std::move(a_section), std::move(a_key));
		int number{};
		const auto end = value.data() + value.size();
		const auto result = std::from_chars(value.data(), end, number);
		return result.ec == std::errc{} && result.ptr == end ? number : a_default;
	}

	float Ini::Number(std::string a_section, std::string a_key, float a_default) const
	{
		const auto value = Get(std::move(a_section), std::move(a_key));
		float number{};
		const auto end = value.data() + value.size();
		const auto result = std::from_chars(value.data(), end, number);
		return result.ec == std::errc{} && result.ptr == end && std::isfinite(number) ? number : a_default;
	}

	std::array<float, 3> Ini::Filter(const std::string& a_section, const std::string& a_key, std::array<float, 3> a_default) const
	{
		return ReadFilter(Get(a_section, a_key), a_default);
	}

	fs::path WeatherFile(const Ini& a_list, const std::string& a_section)
	{
		if (!a_section.starts_with("weather"))
			return {};
		const auto group = ParseID(std::string_view(a_section).substr(7), 10, UINT32_MAX);
		if (group > 0xFFFFFF || a_list.Get(a_section, "WeatherIDs").empty())
			return {};
		const auto file = fs::path(a_list.Get(a_section, "FileName")).lexically_normal();
		if (file.empty() || file.has_root_path() || *file.begin() == "..")
			return {};
		return file;
	}

	std::vector<fs::path> Discover(const fs::path& a_root)
	{
		std::vector<fs::path> roots;
		const auto add = [&](const fs::path& root) {
			if (fs::is_regular_file(root / "enbseries.ini") && fs::is_regular_file(root / "enbseries/enbeffect.fx"))
				roots.push_back(root.lexically_normal());
		};
		add(a_root / "Data");
		add(a_root);
		for (auto path : { "Data/F4SE/Plugins/CommunityShaders/Effects11/Presets", "Data/F4SE/Plugins/CommunityShaders/Presets" }) {
			const auto library = a_root / path;
			if (fs::is_directory(library))
				for (const auto& entry : fs::directory_iterator(library))
					if (entry.is_directory())
						add(entry.path());
		}
		std::sort(roots.begin(), roots.end());
		return roots;
	}

	Preset::Preset(const fs::path& a_root, const Ini& a_changes) :
		folder(a_root / "enbseries")
	{
		Ini ini(a_root / "enbseries.ini");
		ini.Merge(a_changes);
		if (!ini.Active())
			throw std::runtime_error("Preset disabled by UseEffect or UseOriginalPostProcessing.");
		// Presets without the FO4 switch keep the game's existing image-space grade.
		originalColorFilter = ini.Flag("EFFECT", "UseOriginalColorFilter", true);
		disableGameDepthOfField = ini.Flag("EFFECT", "DisableGameDepthOfField");
		originalObjects = ini.Flag("EFFECT", "UseOriginalObjectsProcessing");
		dither = ini.Flag("EFFECT", "EnableDithering");
		nightShadows = ini.Flag("CLOUDSHADOWS", "EnableAtNight", true);
		visorDrops = ini.Flag("RAIN", "PowerArmorHUDRainRefraction");
		supersample = ini.Flag("RAIN", "EnableSupersampling");
		originalTexture = ini.Flag("RAIN", "UseOriginalTexture", true);
		selfReflection = ini.Flag("WATER", "EnableSelfReflection", true);
		flatness = std::clamp(ini.Number("WATER", "ReflectionFlatness", 0), 0.f, 1.f);
		dispersion = ini.Flag("WATER", "EnableDispersion");
		dispersionAmount = std::clamp(ini.Number("WATER", "DispersionAmount", 1), 0.f, 10.f);
		const auto grade = [&](const char* section, const char* name) {
			const float value = ini.Number(section, name, -1);
			return value >= 0 && value <= 2 && std::floor(value) == value ? static_cast<int>(value) : -1;
		};
		displacementQuality = grade("WATER", "DisplacementQuality");
		originalBloom = ini.Flag("EFFECT", "UseOriginalBloom");
		originalAdaptation = ini.Flag("EFFECT", "UseOriginalAdaptation");
		correction.palette = ini.Flag("COLORCORRECTION", "UsePaletteTexture") && fs::is_regular_file(folder / "enbpalette.bmp");
		correction.procedural = ini.Flag("COLORCORRECTION", "UseProceduralCorrection");
		const auto stage = [&](const char* key, const char* name) {
			if (ini.Flag("EFFECT", key))
				stages.emplace_back(name);
		};
		stage("EnablePrepass", "enbeffectprepass.fx");
		stage("EnableDepthOfField", "enbdepthoffield.fx");
		if (!originalBloom)
			stage("EnableBloom", "enbbloom.fx");
		stage("EnableLens", "enblens.fx");
		if (!originalAdaptation)
			stage("EnableAdaptation", "enbadaptation.fx");
		stages.emplace_back("enbeffect.fx");
		stage("EnablePostPassShader", "enbeffectpostpass.fx");

		brightness = std::clamp(ini.Number("COLORCORRECTION", "Brightness", 1), 0.0f, 10000.0f);
		gamma = std::clamp(ini.Number("COLORCORRECTION", "GammaCurve", 1), 1.0f, 2.2f);
		dawn = std::clamp(ini.Number("TIMEOFDAY", "DawnDuration", 2), 0.1f, 6.0f);
		sunrise = std::clamp(ini.Number("TIMEOFDAY", "SunriseTime", 7), 2.0f, 12.0f);
		day = std::clamp(ini.Number("TIMEOFDAY", "DayTime", 13), 0.0f, 24.0f);
		sunset = std::clamp(ini.Number("TIMEOFDAY", "SunsetTime", 19), 0.0f, 23.0f);
		dusk = std::clamp(ini.Number("TIMEOFDAY", "DuskDuration", 2), 0.1f, 6.0f);
		night = std::clamp(ini.Number("TIMEOFDAY", "NightTime", 1), 0.0f, 24.0f);
		const bool force = ini.Flag("ADAPTATION", "ForceMinMaxValues");
		adaptation = { force ? std::clamp(ini.Number("ADAPTATION", "AdaptationMin", 0.1f), 0.0f, 65536.0f) : 0.0f,
			force ? std::clamp(ini.Number("ADAPTATION", "AdaptationMax", 10), 0.0f, 65536.0f) : 65535.0f,
			std::clamp(ini.Number("ADAPTATION", "AdaptationSensitivity", 0.5f), 0.0f, 1.0f),
			std::clamp(ini.Number("ADAPTATION", "AdaptationTime", 1), 0.05f, 100.0f) };
		apertureTime = std::clamp(ini.Number("DEPTHOFFIELD", "ApertureTime", 1), 0.1f, 10.0f);
		focusTime = std::clamp(ini.Number("DEPTHOFFIELD", "FocusingTime", 1), 0.1f, 10.0f);
		water = ini.Flag("EFFECT", "EnableWater");
		sunSpecular = std::clamp(ini.Number("WATER", "SunSpecularMultiplier", 1), 0.f, 1.f);
		fresnelMin = std::clamp(ini.Number("WATER", "FresnelMin", 0), 0.f, 1.f);
		fresnelMax = std::clamp(ini.Number("WATER", "FresnelMax", 1), 0.f, 1.f);
		fresnelPower = std::clamp(ini.Number("WATER", "FresnelMultiplier", 1), 0.f, 4.f);
		reflection = std::clamp(ini.Number("WATER", "ReflectionAmount", 1), 0.f, 1.f);
		muddiness = std::clamp(ini.Number("WATER", "Muddiness", 1), 0.f, 1.f);
		sunLighting = std::clamp(ini.Number("WATER", "SunScatteringMultiplier", ini.Number("WATER", "SunLightingMultiplier", 1)), 0.f, 1.f);
		reflectionBlur = std::clamp(ini.Number("WATER", "ReflectionBlurring", 1), 0.f, 1.f);
		displacement = ini.Flag("WATER", "EnableDisplacement", true);
		parallax = ini.Flag("WATER", "EnableParallax", true);
		caustics = Ini::ParseFlag(ini.Get("WATER", "EnableCaustics"));
		causticsAmount = std::clamp(ini.Number("WATER", "CausticsAmount", 1), 0.f, 10.f);
		filterRays = ini.Flag("GAMEVOLUMETRICRAYS", "ApplyFilter");
		reflections = ini.Flag("EFFECT", "EnableReflections", true);
		puddles = ini.Flag("EFFECT", "EnablePuddleReflections", true);
		reflectionQuality = grade("REFLECTIONS", "Quality");
		sky = ini.Flag("SKY", "Enable");
		drops = ini.Flag("RAIN", "Enable", true);
		forceOpacity = ini.Flag("CLOUDSHADOWS", "ForceOpacity");
		proceduralSun = ini.Flag("EFFECT", "EnableProceduralSun");
		proceduralGradient = sky && ini.Flag("SKY", "UseProceduralGradientWeights");
		sunSize = std::clamp(ini.Number("PROCEDURALSUN", "Size", 1), 0.f, 12.f);
		sunEdge = std::clamp(ini.Number("PROCEDURALSUN", "EdgeSoftness", 0.4f), 0.f, 1.f);
		animatedStars = sky && ini.Flag("SKY", "EnableAnimatedStars");
		starTime = std::clamp(ini.Number("SKY", "StarsAnimationTime", 0.3f), 0.f, 1.f);
		starDensity = std::clamp(ini.Number("SKY", "StarsAnimationDensity", 10), 0.f, 10.f);
		starIntensity = std::clamp(ini.Number("SKY", "StarsAnimationIntensity", 10), 0.f, 10.f);
		const auto occlusion = Ini::ParseFlag(ini.Get("EFFECT", "EnableSSAO"));
		const auto resolution = ini.Number("SSAO_SSIL", "ResolutionScale", 0);
		for (int interior = 0; interior < 2; ++interior) {
			auto& pass = lighting[interior];
			if (water && caustics.value_or(false))
				pass.waterEffects = true;
			pass.shadows = Ini::ParseFlag(ini.Get("EFFECT", "EnableDetailedShadow"));
			pass.firstPersonShadows = ini.Flag("SHADOW", "DetailedShadowFirstPersonModels");
			pass.shadowQuality = grade("SHADOW", "DetailedShadowQuality");
			pass.complexParallax = Ini::ParseFlag(ini.Get("EFFECT", "EnableComplexParallax"));
			// The terrain switch remains independent of mesh parallax.
			if (pass.complexParallax.value_or(false))
				pass.extendedMaterials = true;
			pass.parallaxQuality = grade("COMPLEXPARALLAX", "Quality");
			pass.skylighting = Ini::ParseFlag(ini.Get("EFFECT", "EnableSkylighting"));
			pass.cloudShadows = Ini::ParseFlag(ini.Get("EFFECT", "EnableCloudShadows"));
			pass.imageBased = Ini::ParseFlag(ini.Get("EFFECT", "EnableImageBasedLighting"));
			if (pass.imageBased && interior)
				pass.imageBased = false;
			if (!interior && pass.cloudShadows.value_or(false))
				pass.cloudOpacity = 0.f;
			pass.skin = Ini::ParseFlag(ini.Get("EFFECT", "EnableSubSurfaceScattering"));
			if (pass.skin.value_or(false)) {
				constexpr auto section = "SUBSURFACESCATTERING";
				const bool separate = interior && ini.Flag(section, "EnableSeparateInteriorParameters");
				for (const auto& field : kSkinFields) {
					const float exterior = ini.Number(section, field.key, field.fallback);
					const float value = separate ? ini.Number(section, std::string(field.key) + "Interior", exterior) : exterior;
					pass.layers.*field.value = std::clamp(value, field.low, field.high);
				}
			}
			if (!occlusion)
				continue;
			pass.occlusion = *occlusion && ini.Flag("SSAO_SSIL", interior ? "EnableInterior" : "EnableExterior", true);
			const auto value = [&](const char* key, float fallback) {
				const float exterior = ini.Number("SSAO_SSIL", key, fallback);
				return interior ? ini.Number("SSAO_SSIL", std::string(key) + "Interior", exterior) : exterior;
			};
			pass.intensity = std::max(0.f, value("AOIntensity", 1));
			pass.amount = std::max(0.f, value("AOAmount", 1));
			pass.selfIntersecting = ini.Flag("SSAO_SSIL", "UseSelfIntersecting", true);
			pass.complexOcclusion = Ini::ParseFlag(ini.Get("SSAO_SSIL", "UseComplexAmbientOcclusion"));
			pass.complexFilter = Ini::ParseFlag(ini.Get("SSAO_SSIL", "EnableComplexFilter"));
			pass.blur = grade("SSAO_SSIL", "FilterBluriness");
			pass.samplingQuality = grade("SSAO_SSIL", "SamplingQuality");
			const float scale = ini.Number("SSAO_SSIL", "SourceTexturesScale", 0);
			pass.sourceMip = scale == 1 ? 0 : scale == 0.5f ? 1 : scale == 0.25f ? 2 : -1;
			pass.indirect = ini.Flag("SSAO_SSIL", "UseIndirectLighting") ? std::max(0.f, value("ILAmount", 1)) : 0.f;
			pass.combined = value("AOMixingType", 0) == 2;
			pass.samplingRange = std::max(0.f, ini.Number("SSAO_SSIL", "SamplingRange", 1));
			// Only exact working sizes supported by the FO4 compute kernels.
			pass.resolution = resolution == 1 ? 0 : resolution == 0.5f ? 1 :
			                                    resolution == 0.25f    ? 2 :
			                                                             -1;
		}
		scattering = ini.Flag("EFFECT", "EnableCloudsScattering");
		moonLight = ini.Flag("SKYSCATTERING", "EnableCloudsLightingFromMoon", true);
		scatterEdges = ini.Flag("SKYSCATTERING", "CalculateCloudsEdgeFromScattering");
		cloudEdges = ini.Flag("SKYSCATTERING", "EnableCloudsEdge", true);
		edgeClamp = std::clamp(ini.Number("SKY", "CloudsEdgeClamp", 0.5f), 0.05f, 8.f);
		edgeFadePower = 64.f - 60.f * std::clamp(ini.Number("SKY", "CloudsEdgeFadeRange", 1.f), 0.f, 1.f);
		constexpr const char* periods[]{ "Dawn", "Sunrise", "Day", "Sunset", "Dusk", "Night", "InteriorDay", "InteriorNight" };
		const bool skyAmbient = ini.Flag("EFFECT", "EnableSkyAmbientCalculation");
		const auto readAmounts = [&](const Ini& source, Amounts& amounts, bool weatherFile) {
			for (int unit = 0; unit < 2; ++unit) {
				const auto& pass = lighting[unit];
				if (!pass.skin.value_or(false))
					continue;
				if (!weatherFile) {
					amounts.layers[unit] = pass.layers;
					continue;
				}
				constexpr auto section = "SUBSURFACESCATTERING";
				const bool separate = unit && ini.Flag(section, "EnableSeparateInteriorParameters");
				if (ini.Flag(section, separate ? "IgnoreWeatherSystemInterior" : "IgnoreWeatherSystem", ini.Flag(section, "IgnoreWeatherSystem", true)))
					continue;
				for (const auto& field : kSkinFields) {
					auto& param = amounts.layers[unit].*field.value;
					const auto key = std::string(field.key) + (separate ? "Interior" : "");
					param = std::clamp(source.Number(section, key, param), field.low, field.high);
				}
			}
			for (std::size_t i = 0; i < amounts.bloom.size(); ++i) {
				const auto read = [&](const char* section, const char* prefix, float fallback, float low = 0.f, float high = 10.f) {
					const bool interior = i >= 6;
					if (weatherFile && ini.Flag(section, interior ? "IgnoreWeatherSystemInterior" : "IgnoreWeatherSystem", interior))
						return fallback;
					const auto key = std::string(prefix) + periods[i];
					return std::clamp(source.Number(section, key, source.Number(section, prefix, fallback)), low, high);
				};
				amounts.bloom[i] = read("BLOOM", "Amount", amounts.bloom[i]);
				amounts.lens[i] = read("LENS", "Amount", amounts.lens[i]);
				amounts.flare[i] = read("GAMELENSFLARE", "Intensity", amounts.flare[i], 0, 30000);
				if (water)
					amounts.waterBrightness[i] = read("WATER", "Brightness", amounts.waterBrightness[i]);
				amounts.waves[i] = read("WATER", "WavesAmplitude", amounts.waves[i]);
				amounts.ambient[i] = read("ENVIRONMENT", "AmbientLightingIntensity", amounts.ambient[i], 0, 30000);
				amounts.minimum[i] = read("SKYLIGHTING", "AmbientMinLevel", amounts.minimum[i], 0, 1);
				auto& light = amounts.light[i];
				light.intensity = read("ENVIRONMENT", "DirectLightingIntensity", light.intensity, 0, 30000);
				light.curve = read("ENVIRONMENT", "DirectLightingCurve", light.curve, 0.1f, 8);
				light.desaturation = read("ENVIRONMENT", "DirectLightingDesaturation", light.desaturation, -1, 1);
				light.filterAmount = read("ENVIRONMENT", "DirectLightingColorFilterAmount", light.filterAmount, 0, 1);
				light.ambientDesaturation = read("ENVIRONMENT", "AmbientLightingDesaturation", light.ambientDesaturation, -1, 1);
				if (skyAmbient) {
					light.skyTop = read("ENVIRONMENT", "SkyAmbientTopIntensity", light.skyTop, 0, 30000);
					light.skyBottom = read("ENVIRONMENT", "SkyAmbientBottomIntensity", light.skyBottom, 0, 30000);
				}
				light.pointIntensity = read("ENVIRONMENT", "PointLightingIntensity", light.pointIntensity, 0, 30000);
				light.pointCurve = read("ENVIRONMENT", "PointLightingCurve", light.pointCurve, 0.1f, 4);
				light.pointDesaturation = read("ENVIRONMENT", "PointLightingDesaturation", light.pointDesaturation, -1, 1);
				light.specular = read("ENVIRONMENT", "SpecularAmountMultiplier", light.specular, 0, 30000);
				light.power = read("ENVIRONMENT", "SpecularPowerMultiplier", light.power, 0, 100);
				const auto filter = [&](const char* section, const char* key, const auto& fallback) {
					if (weatherFile && ini.Flag(section, i >= 6 ? "IgnoreWeatherSystemInterior" : "IgnoreWeatherSystem", i >= 6))
						return fallback;
					return source.Filter(section, std::string(key) + periods[i], source.Filter(section, key, fallback));
				};
				light.filter = filter("ENVIRONMENT", "DirectLightingColorFilter", light.filter);
				if (i < 6) {
					amounts.skyScale[i] = read("IMAGEBASEDLIGHTING", "MultiplicativeAmount", amounts.skyScale[i]);
					amounts.cloudOpacity[i] = read("CLOUDSHADOWS", forceOpacity ? "Opacity" : "Amount", amounts.cloudOpacity[i], 0, 4);
				}
				auto& material = amounts.materials[i];
				material.fire = read("FIRE", "FireIntensity", material.fire, 0, 30000);
				material.fireCurve = read("FIRE", "FireCurve", material.fireCurve, 0.1f, 8);
				for (const auto& field : kMaterialFields)
					material.*field.value = read(field.section, field.key, material.*field.value, field.low, field.high);
				if (filterRays)
					material.rayTint = filter("GAMEVOLUMETRICRAYS", "ColorFilter", material.rayTint);
				material.tint = filter("RAIN", "ColorFilter", material.tint);
				material.volumeTint = filter("VOLUMETRICFOG", "ColorFilter", material.volumeTint);
				auto& fog = amounts.fog[i];
				fog.intensity = read("ENVIRONMENT", "FogColorMultiplier", fog.intensity, 0, 30000);
				fog.curve = read("ENVIRONMENT", "FogColorCurve", fog.curve, 0, 8);
				fog.amount = read("ENVIRONMENT", "FogAmountMultiplier", fog.amount);
				fog.power = read("ENVIRONMENT", "FogCurveMultiplier", fog.power);
				fog.filter = filter("ENVIRONMENT", "FogColorFilter", fog.filter);
				fog.filterAmount = read("ENVIRONMENT", "FogColorFilterAmount", fog.filterAmount, 0, 1);
				fog.distanceFade = read("FOG", "DistanceFade", fog.distanceFade);
				fog.verticalFade = read("FOG", "VerticalFade", fog.verticalFade);
				fog.distanceColor = read("FOG", "DistanceColorMultiplier", fog.distanceColor, 0, 30000);
				fog.verticalColor = read("FOG", "VerticalColorMultiplier", fog.verticalColor, 0, 30000);
				fog.sun = read("FOG", "SunIntensity", fog.sun, 0, 30000);
				fog.desaturation = read("FOG", "SunDesaturation", fog.desaturation, -1, 1);
				fog.sunFilter = filter("FOG", "SunColorFilter", fog.sunFilter);
				if (scattering && (!weatherFile || !ini.Flag("SKYSCATTERING", i >= 6 ? "IgnoreWeatherSystemInterior" : "IgnoreWeatherSystem", i >= 6))) {
					auto& s = amounts.scattering[i];
					for (const auto& field : kScatteringFields)
						s.*field.value = read("SKYSCATTERING", field.key, s.*field.value, field.low, field.high);
					s.color = filter("SKYSCATTERING", "ScatteringColor", s.color);
				}
				auto& c = amounts.clouds[i];
				c.glare = read("SUNGLARE", "GlowIntensity", c.glare, 0, 1000);
				if (proceduralSun) {
					c.glow = read("PROCEDURALSUN", "GlowIntensity", c.glow, 0, 30000);
					c.glowCurve = read("PROCEDURALSUN", "GlowCurve", c.glowCurve, 0, 100);
				}
				if (!sky || (weatherFile && ini.Flag("SKY", i >= 6 ? "IgnoreWeatherSystemInterior" : "IgnoreWeatherSystem", i >= 6)))
					continue;
				light.gradient = read("SKY", "GradientIntensity", light.gradient, 0, 30000);
				light.gradientDesaturation = read("SKY", "GradientDesaturation", light.gradientDesaturation, -1, 1);
				c.sunDesaturation = read("SKY", "SunDesaturation", c.sunDesaturation, -1, 1);
				c.sunFilter = filter("SKY", "SunColorFilter", c.sunFilter);
				c.moon = read("SKY", "MoonIntensity", c.moon, 0, 30000);
				c.moonDesaturation = read("SKY", "MoonDesaturation", c.moonDesaturation, -1, 1);
				c.moonFilter = filter("SKY", "MoonColorFilter", c.moonFilter);
				c.moonCurve = read("SKY", "MoonCurve", c.moonCurve, 1, 3);
				c.gradientCurve = read("SKY", "ProceduralGradientWeightCurve", c.gradientCurve, 1, 32);
				for (std::size_t j = 0; j < c.bands.size(); ++j) {
					const auto& keys = kGradientKeys[j];
					auto& band = c.bands[j];
					band.intensity = read("SKY", keys.intensity, band.intensity, 0, 30000);
					band.curve = read("SKY", keys.curve, band.curve, 0.1f, 8);
					band.filter = filter("SKY", keys.filter, band.filter);
				}
				c.stars = read("SKY", "StarsIntensity", c.stars, 0, 30000);
				c.starCurve = read("SKY", "StarsCurve", c.starCurve, 1, 4);
				c.intensity = read("SKY", "CloudsIntensity", c.intensity, 0, 30000);
				c.curve = read("SKY", "CloudsCurve", c.curve, 0.1f, 8);
				c.desaturation = read("SKY", "CloudsDesaturation", c.desaturation, -1, 1);
				c.opacity = read("SKY", "CloudsOpacity", c.opacity, 0, 5);
				c.moonEdge = read("SKY", "CloudsEdgeMoonMultiplier", c.moonEdge, 0, 100);
				c.sun = read("SKY", "SunIntensity", c.sun, 0, 30000);
				c.alphaBoost = read("SKY", "CloudsVertexAlphaBoost", c.alphaBoost, 0, 2);
				// Fallout presets can specify a separate edge intensity for each period.
				c.edge = cloudEdges ? read("SKY", "CloudsEdgeIntensity", c.edge, 0, 30000) : 0;
				c.filter = filter("SKY", "CloudsColorFilter", c.filter);
			}
		};
		base.bloom.fill(0.1f);
		base.lens.fill(1);
		base.ambient.fill(1);
		base.waves.fill(1);
		base.waterBrightness.fill(1);
		base.cloudOpacity.fill(0.5f);
		base.flare.fill(1);
		readAmounts(ini, base, false);
		if (ini.Flag("WEATHER", "EnableLocationWeather")) {
			const Ini mapping(folder / "_locationweather.ini");
			for (const auto& [world, entries] : mapping.sections) {
				const auto worldID = ParseID(world, 16, UINT32_MAX);
				if (worldID == UINT32_MAX)
					continue;
				for (const auto& [location, value] : entries) {
					const auto locationID = PresetID(ParseID(location, 16));
					const auto weatherID = PresetID(ParseID(Lower(value), 16));
					if (locationID && weatherID)
						locations[{ PresetID(worldID), locationID }] = weatherID;
				}
			}
		}
		if (ini.Flag("WEATHER", "EnableMultipleWeathers")) {
			const Ini list(folder / "_weatherlist.ini");
			for (const auto& entry : list.sections) {
				const auto& section = entry.first;
				const auto file = WeatherFile(list, section);
				if (file.empty())
					continue;
				const auto group = ParseID(std::string_view(section).substr(7), 10);
				auto& amounts = overrides[group];
				amounts = base;
				Ini local(folder / file);
				const auto prefix = section + ".";
				for (const auto& [name, entries] : a_changes.sections)
					if (name.starts_with(prefix))
						for (const auto& [key, value] : entries)
							local.Set(name.substr(prefix.size()), key, value);
				readAmounts(local, amounts, true);
				weatherSettings.emplace(group, std::move(local));
				std::istringstream ids(list.Get(section, "WeatherIDs"));
				for (std::string token; std::getline(ids, token, ',');) {
					const auto id = PresetID(ParseID(Lower(Trim(token)), 16));
					// ENB keeps the first matching weather group when a preset repeats an ID.
					if (id)
						weather.try_emplace(id, group);
				}
			}
		}
	}

	Environment Preset::Evaluate(const Frame& a_frame) const
	{
		const auto location = locations.find({ PresetID(a_frame.world), PresetID(a_frame.location) });
		const auto group = [&](std::uint32_t id) {
			if (location != locations.end())
				id = location->second;
			auto it = weather.find(PresetID(id));
			return it == weather.end() ? UINT32_MAX : it->second;
		};
		const float hour = std::clamp(a_frame.hour, 0.0f, 24.0f);
		Environment result;
		result.lighting = lighting[a_frame.interior];
		// Fallout 4 clears lastWeather after a transition. Droplet shaders still sample both slots.
		const auto previousId = a_frame.previous || a_frame.transition < 1 ? a_frame.previous : a_frame.current;
		result.groups = { group(a_frame.current), group(previousId) };
		float transition = std::clamp(a_frame.transition, 0.0f, 1.0f);
		// During a room transition each endpoint may use the cell template.
		// Do not carry this blend into an outdoor weather transition.
		if (a_frame.interior && location == locations.end()) {
			const auto cell = a_frame.lightingTemplate ? group(a_frame.lightingTemplate) : UINT32_MAX;
			const auto resolve = [&](std::uint32_t id) {
				const auto room = id ? group(id) : UINT32_MAX;
				return room == UINT32_MAX ? cell : room;
			};
			const auto target = resolve(a_frame.roomTemplate);
			const auto source = a_frame.roomTransition < 1 ? resolve(a_frame.previousTemplate) : target;
			if (target != UINT32_MAX || source != UINT32_MAX) {
				result.groups = { target, source };
				transition = target == source ? 1 : std::clamp(a_frame.roomTransition, 0.f, 1.f);
			}
		}
		const auto shaderIndex = [](unsigned value) { return value == UINT32_MAX ? 0.0f : static_cast<float>(value); };
		result.weather = { shaderIndex(result.groups[0]), shaderIndex(result.groups[1]), transition, hour };
		const auto distance = [hour](float time) { return std::abs(std::remainder(hour - time, 24.0f)); };
		const float total = distance(night) + distance(day);
		result.daylight = total > 0 ? distance(night) / total : 0.5f;
		const auto finish = [&] {
			const auto lookup = [&](unsigned groupIndex) -> const Amounts& {
				const auto it = overrides.find(groupIndex);
				return it == overrides.end() ? base : it->second;
			};
			const auto& current = lookup(result.groups[0]);
			const auto& previous = lookup(result.groups[1]);
			if (result.lighting.skin.value_or(false)) {
				const auto& from = previous.layers[a_frame.interior];
				const auto& to = current.layers[a_frame.interior];
				for (const auto& field : kSkinFields)
					result.lighting.layers.*field.value = std::lerp(from.*field.value, to.*field.value, result.weather[2]);
			}
			for (std::size_t i = 0; i < base.bloom.size(); ++i) {
				const float weight = i < 4 ? result.time1[i] : result.time2[i - 4];
				result.amounts[0] += weight * std::lerp(previous.bloom[i], current.bloom[i], result.weather[2]);
				result.amounts[1] += weight * std::lerp(previous.lens[i], current.lens[i], result.weather[2]);
				result.flare += weight * (std::lerp(previous.flare[i], current.flare[i], result.weather[2]) - 1);
				result.waves += weight * (std::lerp(previous.waves[i], current.waves[i], result.weather[2]) - 1);
				result.ambient += weight * (std::lerp(previous.ambient[i], current.ambient[i], result.weather[2]) - 1);
				result.lighting.minimum += weight * std::lerp(previous.minimum[i], current.minimum[i], result.weather[2]);
				if (weight <= 0)
					continue;
				const auto blend = [&](float& value, float start, float end, float neutral) {
					value += weight * (std::lerp(start, end, result.weather[2]) - neutral);
				};
				if (result.lighting.imageBased.value_or(false))
					blend(result.lighting.skyScale, previous.skyScale[i], current.skyScale[i], 0);
				if (result.lighting.cloudOpacity)
					blend(*result.lighting.cloudOpacity, previous.cloudOpacity[i], current.cloudOpacity[i], 0);
				constexpr MaterialSettings neutral{};
				const auto& oldMaterial = previous.materials[i];
				const auto& newMaterial = current.materials[i];
				for (const auto& field : kMaterialFields)
					blend(result.materials.*field.value, oldMaterial.*field.value, newMaterial.*field.value, neutral.*field.value);
				for (std::size_t j = 0; j < neutral.tint.size(); ++j) {
					blend(result.materials.rayTint[j], oldMaterial.rayTint[j], newMaterial.rayTint[j], 1);
					blend(result.materials.tint[j], oldMaterial.tint[j], newMaterial.tint[j], 1);
					blend(result.materials.volumeTint[j], oldMaterial.volumeTint[j], newMaterial.volumeTint[j], 1);
				}
				const auto& prev = previous.light[i];
				const auto& next = current.light[i];
				auto& light = result.light;
				blend(light.intensity, prev.intensity, next.intensity, 1);
				blend(light.curve, prev.curve, next.curve, 1);
				blend(light.desaturation, prev.desaturation, next.desaturation, 0);
				blend(light.filterAmount, prev.filterAmount, next.filterAmount, 0);
				blend(light.ambientDesaturation, prev.ambientDesaturation, next.ambientDesaturation, 0);
				blend(result.waterBrightness, previous.waterBrightness[i], current.waterBrightness[i], 1);
				blend(light.pointIntensity, prev.pointIntensity, next.pointIntensity, 1);
				blend(light.pointCurve, prev.pointCurve, next.pointCurve, 1);
				blend(light.pointDesaturation, prev.pointDesaturation, next.pointDesaturation, 0);
				blend(light.specular, prev.specular, next.specular, 1);
				blend(light.power, prev.power, next.power, 1);
				blend(light.skyTop, prev.skyTop, next.skyTop, 0);
				blend(light.skyBottom, prev.skyBottom, next.skyBottom, 0);
				for (std::size_t j = 0; j < light.filter.size(); ++j)
					blend(light.filter[j], prev.filter[j], next.filter[j], 1);
				const auto& oldFog = previous.fog[i];
				const auto& newFog = current.fog[i];
				auto& fog = result.fog;
				blend(fog.intensity, oldFog.intensity, newFog.intensity, 1);
				blend(fog.curve, oldFog.curve, newFog.curve, 1);
				blend(fog.amount, oldFog.amount, newFog.amount, 1);
				blend(fog.power, oldFog.power, newFog.power, 1);
				blend(fog.filterAmount, oldFog.filterAmount, newFog.filterAmount, 0);
				blend(fog.distanceFade, oldFog.distanceFade, newFog.distanceFade, 1);
				blend(fog.verticalFade, oldFog.verticalFade, newFog.verticalFade, 1);
				blend(fog.distanceColor, oldFog.distanceColor, newFog.distanceColor, 1);
				blend(fog.verticalColor, oldFog.verticalColor, newFog.verticalColor, 1);
				blend(fog.sun, oldFog.sun, newFog.sun, 1);
				blend(fog.desaturation, oldFog.desaturation, newFog.desaturation, 0);
				for (std::size_t j = 0; j < fog.filter.size(); ++j) {
					blend(fog.filter[j], oldFog.filter[j], newFog.filter[j], 1);
					blend(fog.sunFilter[j], oldFog.sunFilter[j], newFog.sunFilter[j], 1);
				}
				if (scattering) {
					const auto& from = previous.scattering[i];
					const auto& to = current.scattering[i];
					constexpr Scattering defaults{};
					for (const auto& field : kScatteringFields)
						blend(result.scattering.*field.value, from.*field.value, to.*field.value, defaults.*field.value);
					for (std::size_t j = 0; j < from.color.size(); ++j)
						blend(result.scattering.color[j], from.color[j], to.color[j], 1);
				}
				blend(result.clouds.glare, previous.clouds[i].glare, current.clouds[i].glare, 1);
				if (proceduralSun) {
					blend(result.clouds.glow, previous.clouds[i].glow, current.clouds[i].glow, 0.4f);
					blend(result.clouds.glowCurve, previous.clouds[i].glowCurve, current.clouds[i].glowCurve, 10);
				}
				if (sky) {
					blend(light.gradient, prev.gradient, next.gradient, 1);
					blend(light.gradientDesaturation, prev.gradientDesaturation, next.gradientDesaturation, 0);
					const auto& from = previous.clouds[i];
					const auto& to = current.clouds[i];
					auto& c = result.clouds;
					blend(c.sunDesaturation, from.sunDesaturation, to.sunDesaturation, 0);
					blend(c.moon, from.moon, to.moon, 1);
					blend(c.moonCurve, from.moonCurve, to.moonCurve, 1);
					blend(c.moonDesaturation, from.moonDesaturation, to.moonDesaturation, 0);
					blend(c.gradientCurve, from.gradientCurve, to.gradientCurve, 4);
					for (std::size_t j = 0; j < c.sunFilter.size(); ++j) {
						blend(c.sunFilter[j], from.sunFilter[j], to.sunFilter[j], 1);
						blend(c.moonFilter[j], from.moonFilter[j], to.moonFilter[j], 1);
					}
					blend(c.stars, from.stars, to.stars, 1);
					blend(c.starCurve, from.starCurve, to.starCurve, 1);
					for (std::size_t j = 0; j < c.bands.size(); ++j) {
						auto& band = c.bands[j];
						const auto& a = from.bands[j];
						const auto& b = to.bands[j];
						blend(band.intensity, a.intensity, b.intensity, 1);
						blend(band.curve, a.curve, b.curve, 1);
						for (std::size_t k = 0; k < band.filter.size(); ++k)
							blend(band.filter[k], a.filter[k], b.filter[k], 1);
					}
					blend(c.intensity, from.intensity, to.intensity, 1);
					blend(c.curve, from.curve, to.curve, 1);
					blend(c.desaturation, from.desaturation, to.desaturation, 0);
					blend(c.opacity, from.opacity, to.opacity, 1);
					blend(c.alphaBoost, from.alphaBoost, to.alphaBoost, 0);
					blend(c.moonEdge, from.moonEdge, to.moonEdge, 2);
					blend(c.sun, from.sun, to.sun, 1);
					blend(c.edge, from.edge, to.edge, 0);
					for (std::size_t j = 0; j < c.filter.size(); ++j)
						blend(c.filter[j], from.filter[j], to.filter[j], 1);
				}
			}
			if (!nightShadows && result.lighting.cloudOpacity)
				*result.lighting.cloudOpacity *= std::clamp(1.f - result.time2[1], 0.f, 1.f);
			const auto blend = [&](float duration) { return std::clamp(a_frame.timer[3] / duration, 0.0f, 1.0f); };
			result.adaptation = adaptation;
			result.adaptation[3] = blend(adaptation[3]);
			result.focus = { 0, 0, blend(apertureTime), blend(focusTime) };
		};
		if (a_frame.interior) {
			result.time2 = { 0, 0, result.daylight, 1 - result.daylight };
			finish();
			return result;
		}

		// Interpolate the nearest two markers on the 24-hour clock, including across midnight.
		const float times[]{ night, sunrise - dawn, sunrise - dawn * 0.5f, sunrise, day, sunset, sunset + dusk * 0.5f, sunset + dusk };
		const int index[]{ 5, 5, 0, 1, 2, 3, 4, 5 };
		float before = 24, after = 24;
		int left = 5, right = 5;
		for (int i = 0; i < 8; ++i) {
			const float since = std::fmod(hour - times[i] + 48, 24.0f);
			if (since < before) {
				before = since;
				left = index[i];
			}
			if (24 - since < after) {
				after = 24 - since;
				right = index[i];
			}
		}
		float weights[6]{};
		weights[left] += after / (before + after);
		weights[right] += before / (before + after);
		if (weights[2] > 0) {
			weights[2] = std::pow(weights[2], 0.6f);
			// A custom DayTime can sit next to dawn or dusk instead of sunrise or sunset.
			const auto other = left == 2 ? right : left;
			if (other != 2)
				weights[other] = 1 - weights[2];
		}
		result.time1 = { weights[0], weights[1], weights[2], weights[3] };
		result.time2 = { weights[4], weights[5], 0, 0 };
		finish();
		return result;
	}
}
