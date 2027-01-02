# Performance Overlay

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Skyrim shader-family enum | Native family IDs and names; family 4 is labeled `DFPrePass / DFLight` | Both deferred subclasses share family 4 |
| Divergence | A/B snapshots include all settings | Healthy, schema-declared live-effect fields plus the shader ownership | Activation and restart-only fields cannot change live; ownership can, by binding stock shaders |
| Divergence | A/B compares user-edited settings | "Measure CS cost" alternates custom shaders on and off and reports the frame-time difference | Switched-off features still cost a branch and their compiled-in code in injected variants; only stock shaders show it |
| Divergence | The draw-call table turns a shader family off directly, and the Total row turns off all | A click on a family switches its shader ownership until the game closes; `DFPrePass / DFLight` switches both. Numpad * covers Total | A live ownership bypass is not acceptable: features must suspend with the shaders they need |
| Pending | Captured TEST columns in the draw-call table | A/B comparison shows both sides instead | |
| Divergence | Each style sets its own window padding | Every style uses the menu theme's padding, and Compact Bar takes half of it vertically | The menu host opens the window before the overlay draws |
| Divergence | Dim labels use the theme's disabled text color | Opaque color 70% of the way from the theme's background to its text | Disabled text, 30% opaque in the menu host's theme, fades into the scene behind the overlay |
| Divergence | Post-FG figures use a fixed 2x | DLSS-G figures use measured presented frames per real frame; FSR keeps 2x | Multi-frame generation and declined generation present other ratios |
| Divergence | Present time is the CPU wait inside the presenting swap chain call | Present time brackets `Main::Swap`, which includes DearModdingUI's own draw | The UI host draws inside Present, and FO4 exposes no narrower boundary |
