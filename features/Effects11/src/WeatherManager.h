#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

class WeatherManager
{
public:
	static WeatherManager& GetSingleton();

	struct WeatherEntry
	{
		std::string fileName;
		std::vector<uint32_t> weatherIDs;
	};

	void Initialize();
	void LoadWeatherList();
	void LoadLocationWeather();

	/** @brief Looks up a listed weather independently of EnableMultipleWeathers. */
	WeatherEntry* FindWeatherEntry(uint32_t weatherID);

	/// @brief Gets the effective weather ID, checking for location-based overrides first.
	/// @param actualWeatherID The real weather form ID from the game
	/// @return Location-mapped weather ID if applicable, otherwise the actual weather ID
	uint32_t GetEffectiveWeatherID(uint32_t actualWeatherID);

	/// @brief Gets the ENB SDK weather index of a weather ID: N for its [WEATHERnnn] section.
	/// @return 0 when the weather is not listed or EnableMultipleWeathers is off ("weather not captured")
	uint32_t GetWeatherIndex(uint32_t weatherID) const;

	const std::unordered_map<std::string, WeatherEntry>& GetWeatherEntries() const { return weatherEntries; }

	std::unordered_map<std::string, std::filesystem::path> GetWeatherFiles() const;

	// FO4: an edit belongs to the file, so it reaches every group that names it.
	/** @brief The weather IDs of every group whose file is this entry's file. */
	std::vector<uint32_t> GetWeathersSharingFile(const WeatherEntry& a_entry) const;

	/** @brief Drops the load-order index; ENB weather list and location keys are matched without it. */
	static constexpr uint32_t LocalFormIDMask = 0x00FFFFFF;
	// FO4: a light plugin's record keeps its FE prefix and light index, or FE040CB5 and 00040CB5 would select the same weather.
	/** @brief A form ID as weather list and location keys match it: whole for light-plugin records, else without the load-order index. */
	static constexpr uint32_t PresetFormID(uint32_t formID) { return (formID >> 24) == 0xFE ? formID : formID & LocalFormIDMask; }

private:
	std::unordered_map<std::string, WeatherEntry> weatherEntries;
	std::unordered_map<uint32_t, std::string> weatherIDMap;

	// Location weather: worldSpaceID -> (locationID -> fakeWeatherID)
	std::unordered_map<uint32_t, std::unordered_map<uint32_t, uint32_t>> locationWeatherMap;

	void ParseWeatherIDs(const std::string& weatherIDsStr, std::vector<uint32_t>& weatherIDs);
	uint32_t ParseHexID(const std::string& hexStr);
};