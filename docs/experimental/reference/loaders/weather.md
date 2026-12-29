---
channel: experimental
promote_to: reference/loaders/weather.md
---

# Weather loader (`DynamicWeatherProfile` & Regional Weather)

The `weather` loader creates or patches `DynamicWeatherProfile` simulation tables (`WeatherSimulationEntry`) and adjusts regional `DynamicRegionalWeather` / `StaticRegionalWeather` assets from `mods/<Mod>/weather/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/weather/10-weather.jsonc
```

- **Phase:** `GameInstanceInit` (zero runtime ticks; edits take effect natively through `WeatherSubsystem`).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/weather.schema.json`
- **Experimental schema download:** [weather.schema.json](../../schemas/weather.schema.json)
- **Cooked PAK lane:** `NativeRegistries.WeatherProfiles`
- **Config toggles:** `[loaders] weather = true`, `[loaderLogging] weather = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/weather.schema.json",
  "NewProfiles": {
    "MonsoonSeason": {
      "Entries": [
        {
          "WeatherType": "Rain_Heavy",
          "WeightedProbability": 60,
          "MinActiveMinutes": 10.0,
          "MaxActiveMinutes": 25.0
        },
        {
          "WeatherType": "Rain_LightningStorm",
          "WeightedProbability": 30,
          "MinActiveMinutes": 5.0,
          "MaxActiveMinutes": 15.0,
          "MinWeatherDayNum": 2
        }
      ]
    }
  },
  "RegionalWeather": {
    "/Game/Gameplay/Weather/DA_RegionalWeather_Swamp.DA_RegionalWeather_Swamp": {
      "AlternativeWeatherProfile": "/Game/RuneSchema/MyMod/Weather/WEATHER_MonsoonSeason.WEATHER_MonsoonSeason",
      "DailyChanceOfAlternative": 0.4
    }
  }
}
```

Supported `EWeatherType` values: `Default`, `Sunny`, `Rain_Light`, `Rain_Heavy`, `Rain_Storm`, `Rain_LightningStorm`, `Fog`, `Cloudy`, `Velgar_BossFight`, `Sandstorm`.
