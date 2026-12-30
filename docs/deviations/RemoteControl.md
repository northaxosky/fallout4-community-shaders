# Remote Control

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | `capture renderdoc` triggers a global capture of `frames` frames | Adds `device` (`d3d11` default, `d3d12`); `d3d12` is refused unless Frame Generation presents on D3D12 | A global trigger misses the game D3D11 frame behind the facade ([RenderDoc](RenderDoc.md)) |
| Divergence | `capture` returns `queued` and no artifact | Returns `requestId`; `communityshaders.capture.completed` reports `captures:[{path,bytes}]` or `error` | A caller cannot otherwise find the file |
| Divergence | `feature toggle` flips `Feature::loaded` and answers `queued` | Flips the framework `enabled` switch of a loaded feature and answers `{enabled}` | `loaded` stops CPU work while compiled shaders keep reading stale data |
| Divergence | `feature set` ignores unknown keys | Unknown and restart-only keys are refused (`unknown`/`restartOnly`) and nothing is applied | Restart-only settings cannot change live |
| Divergence | `feature reset`, `settings load`, `settings reset` act in memory over every feature | Act on loaded features only, apply live fields only, and save | Unloaded features have no engine state to republish |
| Divergence | `inspect shadercache` reports the compile set and `currentFailedCount`; `shaderRecompiled` fires when the set ends | Reports the running runtime compile batch and disk-cache counters, no `currentFailedCount`; the event fires per batch | FO4 compiles variants on demand |
| Divergence | No debug-view selection | `feature debugView` selects a feature debug view live, not persisted | Validation switches views without a restart |
| Divergence | No debug overrides | `feature debugOverride` pins a feature's debug values, such as Wetness Effects' wetness and rain, not persisted | Validation needs a wet scene without waiting for rain |
| Divergence | `frames` reads the frame time and the CPU time of the Present thread and process as whole columns | It reads the shared profiler: frame time, D3D11 and D3D12 pass times, generated frame count and event markers. `read` names the slowest frames with their passes; `columns:true` adds the full arrays | One timing source for the menu, `inspect profiler` and recordings, and a stutter needs its cause named |
| Divergence | File watching is an Advanced menu setting only | `shadercache reloadOnSave` switches reload on save for the session | Shader edits are checked from a script |
| Divergence | `capture screenshot` returns `queued` and no artifact | Returns `requestId`; `communityshaders.capture.completed` reports `kind:"screenshot"` with `path,bytes,hdr` or `error`; saves SDR unless `hdr:true` | A caller cannot otherwise find the file, and image viewers show HDR10 PNGs washed out ([Screenshot](Screenshot.md)) |
| Divergence | No CS cost measurement | `communityshaders.perf` runs scripted Performance Overlay comparisons of custom shaders or live settings | Validation needs a scripted cost reading ([Performance Overlay](PerformanceOverlay.md)) |
| Divergence | A Nsight Perf pass ends before Present, so the overlay is not measured | A pass brackets `Main::Swap`, so the DearModdingUI overlay and Present are measured | `Main::Swap` renders and presents |
| Divergence | `inspect profiler` reports D3D11 passes | Adds `d3d12Passes` {name,gpuMs,gpuAvgMs,gpuP95Ms} from D3D12 timestamps | DLSS/FSR and the D3D12 present run on the private D3D12 device |
