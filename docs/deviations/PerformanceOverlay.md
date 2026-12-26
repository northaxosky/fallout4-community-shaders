# Performance Overlay

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Skyrim shader-family enum | Native family IDs and names; family 4 is labeled `DFPrePass / DFLight` | Both deferred subclasses share family 4 |
| Divergence | A/B snapshots include all settings | Healthy, schema-declared live-effect fields plus the shader ownership | Activation and restart-only fields cannot change live; ownership can, by binding stock shaders |
| Divergence | A/B compares user-edited settings | "Measure CS cost" alternates custom shaders on and off and reports the frame-time difference | Switched-off features still cost a branch and their compiled-in code in injected variants; only stock shaders show it |
| Pending | Manual shader-family/Total toggles and captured TEST columns in the draw-call table | Family instrumentation is read-only | A live ownership bypass is not acceptable |
| Pending | Selectable overlay styles (OSD, Compact Bar, Analysis, Minimal) and the redesigned Classic layout | One Classic layout | Needs its own layout pass on DearModdingUI, whose managed overlay has a fixed 600 px minimum |
| Divergence | Post-FG figures use a fixed 2x | DLSS-G figures use measured presented frames per real frame; FSR keeps 2x | Multi-frame generation and declined generation present other ratios |
| Divergence | Present time is the CPU wait inside the presenting swap chain call | Present time brackets `Main::Swap`, which includes DearModdingUI's own draw | The UI host draws inside Present, and FO4 exposes no narrower boundary |
