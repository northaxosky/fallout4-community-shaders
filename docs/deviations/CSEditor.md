# CS Editor

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Weathers labeled by name, editor ID or decimal FormID | `EditorID (0xLocalID~Plugin)`, the per-weather TOML key | FO4 weathers have no full name; the key pastes into `[features.<key>.weather]` |
| Forced | Type filters: Pleasant, Cloudy, Rainy, Snow, Aurora, Aurora Sun | Same bits labeled Pleasant, Cloudy, Rainy, Dusty, Radstorm, Radstorm Sun; radstorm outranks dust for color | Vanilla FO4 sets the Snow bit only on Glowing Sea haze, dust and radstorms, and the aurora bits only on radstorms |
| Divergence | Time-sensitive menus: Loading, SleepWait, Map | Loading, SleepWait, Pipboy | FO4 fast travel starts from the Pip-Boy map |
| Divergence | Weather overrides edited in the Weather Widget, stored in Scene Manager's weather scope | Edited on the CS Editor page, stored in each feature's `[features.<key>.weather]` TOML map | One settings file; the feature's schema says what an entry may hold |
| Divergence | Time of day, interior and location overrides in Scene Manager's own files and window | On the CS Editor page, in each feature's `[features.<key>.scene]` map: `interior`, `night`, `"0xID~Plugin"`, `"0xID~Plugin@night"` | Same store and checks as the weather overrides |
| Divergence | Weather overrides take settings that blend; IBL has no switches there | IBL also takes `EnableIBL`, `DALCMode` and its fallback switches, which flip halfway through the transition | Weather profiles saved by earlier versions hold them |
| Divergence | Development Conditions sits on the Advanced and Remote Control pages, runs `tcl` and forces weather `81a` | On the CS Editor page, without `tcl`; it locks CommonwealthClear outdoors | The time and weather locks work only while CS Editor is loaded, and losing collision surprises the user |
| Divergence | Colors use the ImGui color editor with a picker | A popup with three 0-255 sliders and a hex box | The forwarding UI has no color picker |
| Divergence | Palette window with favorites, recent colors and used-color counts, which color rows accept by drag and drop | 16 favorites and 16 recent colors in every color popup | A click in the popup replaces the window and the drag |
| Divergence | Weather details in a window you can move | In the shared status window at the bottom right, on a saved switch and a hotkey | The same window already shows other features' status |
| Divergence | Wind panel shows wind relative to the player using a 30.5 degree offset | Player heading only | The offset is Skyrim-calibrated |
| Divergence | Transition length and easing always run | They run while CS Editor is loaded | Upstream's editor is core code; FO4 loads each feature from the TOML |
| Divergence | Preset packs are folders with a JSON manifest: Baseline packs hold settings, CS packs hold scene layers | One TOML file per preset holds settings and scene overrides, with the details in `[meta]`; pictures sit in a folder with the preset's name | One stack; files saved by earlier versions stay valid |
| Forced | Preset pictures can be WebP | PNG, JPEG, BMP, GIF, TIFF or DDS | The menu library does not read WebP |
| Divergence | The preset search covers name, author, description and tags | Also a tag choice | Tags are the only grouping; FO4 presets have no types |
| Divergence | A clicked screenshot fills the screen, with arrows to the next one | It opens at the page's width; a click closes it | The menu library has no full-screen layer |
| Divergence | New Baseline packs enable themselves; a startup message names the ones that conflict | Only the player enables a preset; the page lists every conflict | A file the player exported must not change the game by itself |
| Divergence | Presets may set restart-only settings and turn features off at boot | Presets hold settings that apply live | Enabling a preset never needs a restart |
| Divergence | Weather, cell and lighting template widgets in their own windows, one JSON file per record | One Records page in the CS Editor; only the edited rows are saved, in `[features.CSEditor.<type>."0xID~Plugin"]` | Presets, undo and Reset work on them like on every setting |
| Forced | Ambient color, ambient specular color and fresnel power | Not offered; the six ambient directions are | No FO4 shader reads them |
| Divergence | Cell and lighting template widgets | Also the lighting template of the current room | FO4 rooms can replace the lighting of their cell. Interiors with sky lighting take the weather instead, and the page says so |
| Forced | Weather values for 4 times of day | 8 times of day | FO4 weathers store 8 |
| Superseded | Godray, imagespace, lens flare and precipitation editors; the weather editor's sky, sunlight, fog, cloud and effect lighting settings | Not ported; rain density and box size stay | Physical Sky, Post Processing and Real Rain replace them |
| Divergence | A docked editor window draws a copy of the frame in a viewport and pauses time itself | One window over the live game with the same content as the menu page; the menu library pauses the game while the window has the mouse, unless FallSouls mode is on | The menu library has no docking, and the live game needs no copy |
| Divergence | Free camera and play mode previews with a lock key | Fly starts the free camera; the window hotkey returns the mouse, and closing the window, dying, saving or loading returns the camera | A save made in the free camera loads in the free camera |
| Divergence | A location transition length per setting | One per place and feature, `__transition` in the entry | One place needs one length |
| Pending | Weather parents with inherit switches | Copy from takes the values of another record once | Not very useful right now |
| Pending | Visual effect editor (art object, effect shader and flags) | A weather can pick another visual effect; the effect itself is not editable | Not very useful right now |
| Pending | Pause a single override | A switch per feature and scene; Reset drops one value | Not very useful right now |
| Pending | Copy overrides with a preview and a choice of settings | Copy from merges every override of the picked scene | Not very useful right now |
| Pending | Record lists filter by plugin, flags and favorites, and show recent records and what uses a record | Search and an edited filter | Not very useful right now |
| Pending | Presets export single settings | Whole features | Not very useful right now |
| Pending | Light fade start and end and directional fade of cells and lighting templates | Not editable | Not very useful right now; whether FO4 uses them is unchecked |
