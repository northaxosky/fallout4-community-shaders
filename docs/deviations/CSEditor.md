# CS Editor

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Weathers labeled by name, editor ID or decimal FormID | `EditorID (0xLocalID~Plugin)`, the per-weather TOML key | FO4 weathers have no full name; the key pastes into `[features.<key>.weather]` |
| Forced | Type filters: Pleasant, Cloudy, Rainy, Snow, Aurora, Aurora Sun | Same bits labeled Pleasant, Cloudy, Rainy, Dusty, Radstorm, Radstorm Sun; radstorm outranks dust for color | Vanilla FO4 sets the Snow bit only on Glowing Sea haze, dust and radstorms, and the aurora bits only on radstorms |
| Divergence | Time-sensitive menus: Loading, SleepWait, Map | Loading, SleepWait, Pipboy | FO4 fast travel starts from the Pip-Boy map |
| Divergence | Weather overrides edited in the Weather Widget, stored in Scene Manager's weather scope | Edited on the CS Editor page, stored in each feature's `[features.<key>.weather]` TOML map | One settings file; the feature's schema says what an entry may hold |
| Divergence | Time of day, interior and location overrides in Scene Manager's own files and window | On the CS Editor page, in each feature's `[features.<key>.scene]` map: `interior`, `night`, `"0xID~Plugin"`, `"0xID~Plugin@night"` | Same store and checks as the weather overrides |
| Divergence | Weather overrides take settings that blend; IBL has no switches there | IBL also takes `EnableIBL`, `DALCMode` and its fallback switches, which flip halfway through the transition | Weather profiles saved by earlier versions hold them |
| Divergence | Lightning color uses a color editor | Three 0-255 sliders | The forwarding UI has no color editor |
| Divergence | Wind panel shows wind relative to the player using a 30.5 degree offset | Player heading only | The offset is Skyrim-calibrated |
| Divergence | Transition length and easing always run | They run while CS Editor is loaded | Upstream's editor is core code; FO4 loads each feature from the TOML |
| Pending | Weather detail overlay, editor window shell, form widgets, light editor, palette, interior-only panel, picking a place you are not in, a transition length per location | Not ported | |
