# Presets with record edits

A preset can change weathers, interior cells, lighting templates, visual effects and precipitation
without a plugin. The edits apply even when the player does not load CS Editor.

1. Edit the records under CS Editor > Records.
2. On the Presets page, tick CS Editor and "Scene overrides and record edits", then Export.
3. Ship the file as `Data\F4SE\Plugins\FO4CommunityShaders\Presets\<name>.toml`.

```toml
[meta]
schema_version = 1
required_plugins = ["Fallout4.esm"]

[features.CSEditor.weathers."0x2b52a~fallout4.esm"]
wind_speed = 40
ambient_z_neg = ["#8DA0B1", "#9FB4C6", "#8A7C6E", "#1A2230", "#5B6472", "#97AABC", "#94938F", "#4A4C55"]

[features.CSEditor.cells."0x1fa4b~fallout4.esm"]
ambient_from_template = false
ambient_z_neg = "#2B2F33"
```

- The key is the form ID without the load order digits, then the plugin.
- The sections are `weathers`, `cells`, `lighting_templates`, `visual_effects` and `precipitation`.
- A row by time of day holds 8 values: sunrise, day, sunset, night, early sunrise, late sunrise, early
  sunset, late sunset.
- A link to another record is a key such as `precipitation = "0x1f2a3~fallout4.esm"`. `""` means none.
- An interior room can have its own lighting template, which replaces the lighting of its cell. Edit it as
  "Current Room Template". An interior with sky lighting takes its lighting from the weather.
- A weather can follow another one: `parent = "0x2b52a~fallout4.esm"` and
  `inherit = ["wind_speed", "stars"]`. The named rows take the parent's values, its edits included.
- Rows that the file leaves out keep the value of a lower preset or of the record. `__enabled = false`
  keeps an entry without applying it.
- The player's own edit of a row wins over the preset.

## Pictures

A preset can have a logo, a cover and screenshots. Pick them in the export form, or name them in `[meta]`:

```toml
logo = "logo.png"
cover = "cover.jpg"
screenshots = ["screenshot1.png", "screenshot2.png"]
```

- The files go in a folder beside the preset file with the preset's name: `Presets\<name>\logo.png`. Ship that
  folder too.
- They can be PNG, JPEG, BMP, GIF, TIFF or DDS, up to 8192 pixels on a side and 64 MiB.
