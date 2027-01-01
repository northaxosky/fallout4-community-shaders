# Deviations from upstream

Differences between the FO4 port and [Skyrim Community Shaders][upstream], one file per feature.
Only output, user-visible behavior and unported or N/A upstream functionality are recorded.
Classification rules live in [FEATURES](../FEATURES.md#classification).

| Kind | Meaning |
|---|---|
| Forced | A FO4 engine difference leaves no alternative. |
| Divergence | FO4-specific design or behavior upstream lacks. |
| Pending | Upstream functionality not ported yet. |
| Superseded | Upstream functionality another feature replaces; never ported. |
| N/A | Upstream functionality with no FO4 counterpart. |

## Cross-cutting

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | World shading in forward `Lighting` passes | Deferred prepass, light, composite and tiled families (`DFPrepass`, `DFLight`, `DFComposite`, `DFTiledLighting`) host the consumers | FO4 world draws emit no forward BSLighting passes |
| Forced | FrameBuffer at b12 | FrameBuffer binds at b4 | Reconstructed engine shaders own b12 |
| Forced | Single perspective depth | One R32_FLOAT canonical world-projection depth at t17 | Native depth combines first-person and world projections |
| Forced | Ambient SH projects sRGB-decoded DALC axis colors | Axis colors decode with power 2.2; vanilla ambient replays from b7 DALC rows | Native lighting evaluates DALC with power 2.2 |
| Forced | One sun and one ambient set for every cell | Inside a clip volume, the shared sun and ambient are the cell's own; sun glare, Terrain Shadows, Cloud Shadows and Sky Sync keep the weather's | FO4 lights rooms with a view of distant land by the cell's light, and only the land outside by the weather |
| Forced | Linear Lighting is optional | Shaders always compile with `ENABLE_LL`; b6 publishes identity diffuse decode and no pi on sun radiance | FO4 deferred HDR and sun inputs are already linear |
| Forced | `EFFECTS11` is defined for engine shaders while a preset runs | Never defined | It would replace `ENABLE_LL` paths of the shared `ColorManagement.hlsli`, which FO4 always compiles |
| Divergence | b7 LLF block; zero `cubemapCreatorSettings` semantics | One FO4-only 240-byte b7 holds debug-view state, `DeltaTime`, per-feature enable flags, DALC rows, the sun glare color and direction, the grass wind clock and Vanilla PBR settings; b6 `cubemapCreatorSettings` stays zero | Single-substrate ABI |
| Forced | `Util::IsInterior()`: interior cell, or `kNoSky`/`kFixedDimensions` worldspace | `engine::IsInterior()`: interior cell, `kNoSky`, or `Sky::mode != kFull`; shared by Skylighting, Dynamic Cubemaps | FO4 sets `kFixedDimensions` on open-sky worldspaces such as Diamond City |
| Pending | FrameParams (except y), celestial/HDR/map/shadow fields | Zero or absent; FrameParams.y is 1 | No FO4 source is consumed yet; y selects the clustered grid's screen UV |
| Forced | Effect lighting reads `input.WorldPosition` and `ExtraFlags` | Position rebuilt from `SV_POSITION` and depth; `InWorld` is published per draw in a b8 descriptor | FO4 `BSEffect` PS has no world position or per-draw flags |
| Forced | Skyrim point-light term in `Effect.hlsl` | FO4's four-light term stays for draws outside the world or without a built light grid; world draws replace it with the clustered term | FO4 `PerGeometry` layout |
| Divergence | Lit effects always take scene sun and ambient | Only while an effect-lighting consumer (Skylighting, Terrain, Volumetric or Cloud Shadows, IBL) is enabled; otherwise stock `DLightColor` | Effect lighting stays stock unless a loaded feature consumes it; a live-disabled consumer matches unloaded. When only the preset controls cloud shadows on uncoloured reflective falloff materials without blend or palette flags, the shadow attenuates the original sun component |
| Divergence | Stock shader families | Effect, DistantTree, Sky and Lighting are replaced for feature consumers; Utility, Particle and BloodSplatter stay stock | No current feature consumes the stock ones |
| Forced | Startup shader compilation blocks the main thread at `kDataLoaded` | The main menu holds Continue, Load and New Game behind a spinner until compilation ends or the player presses Esc; loads that bypass the menu are not held | FO4 presents on the main thread, so blocking it freezes the window |
| Divergence | Startup compile threads last until the player skips to background mode | They drop to half the performance core threads when the player skips the wait or the main menu closes | Loads are held until the batch ends, so later compiles run during play |
| Divergence | The custom shaders hotkey changes a setting that Save Settings stores | Numpad * lasts until the game closes and is never saved | A stray key press must not turn shaders off for good |
| Divergence | Enable File Watcher is saved with the settings, and an edit clears the cached shaders it touches | Reload shaders on save is off at every start, and a shader that fails to compile keeps its last working version | A saved switch would poll the shader folder for players, and a typo should not remove a shader from the scene |
| Divergence | Shader blocking also covers compute shaders and shows draw counts | It lists the vertex and pixel shaders drawn since the last block; the family keeps its ownership and the blocked shader draws stock, as one still compiling does | The list comes from the binding cache, so it costs nothing while off |
| Divergence | The shader file check skips missing files | A missing file is reported beside the changed ones | One package holds every feature, so a missing file means a broken install |
| Divergence | Undo records what the drawn page or widget changed | Undo records each saved change, wherever it was made; enabling, reordering or editing presets clears the steps | Every setting change goes through one save path, and a preset change moves the values under every step |
| Divergence | The feature list shows each feature's frame cost | A row on the feature's page shows it, and the Debug section has the breakdown | The menu host draws the feature list and takes no text beside a name |
| Divergence | The feature list has a Modified filter | Each page has a Changed only filter for its settings | The feature list belongs to DearModdingUI, which filters rows and not pages |
| N/A | The integrity check also verifies the DLL's signature | | The DLL is not signed |
| N/A | Actor focus shadows forced off (`iNumFocusShadow` 0) | The game's `iMaxFocusShadows` settings stay in charge | FO4 samples these maps in their own sun pass; without them a raised hand casts almost no shadow on the face |
| N/A | Shadow Caster Flag Fix | | FO4's shadow-map pass list already skips geometry without Cast Shadows |
| N/A | Region Light Emittance Fix | | FO4 blends the current weather at full weight, so the missing previous weather carries none |
| Divergence | `D3D11CreateDeviceAndSwapChain` requests `{ 11_1 }` only | Native creation requests `{ 11_1, 11_0 }`; host-owned presentation still requires `11_1` | Feature-level 11.0 GPUs crashed at startup |

## Features

- [Frame Annotations](FrameAnnotations.md)
- [Light Limit Fix](LightLimitFix.md)
- [Vanilla PBR](VanillaPBR.md)
- [WaterEffects](WaterEffects.md)
- [Wetness Effects](WetnessEffects.md)
- [Real Rain](RealRain.md)
- [Unified Water](UnifiedWater.md)
- [Performance Overlay](PerformanceOverlay.md)
- [Terrain Shadows](TerrainShadows.md)
- [LOD Blending](LODBlending.md)
- [Terrain Variation](TerrainVariation.md)
- [Terrain Blending](TerrainBlending.md)
- [Grass Collision](GrassCollision.md)
- [Better Grass](GrassOptimizations.md)
- [Grass Lighting](GrassLighting.md)
- [Extended Materials](ExtendedMaterials.md)
- [Dynamic Cubemaps](DynamicCubemaps.md)
- [Image Based Lighting](IBL.md)
- [RenderDoc](RenderDoc.md)
- [Remote Control](RemoteControl.md)
- [TruePBR](TruePBR.md)
- [Screenshot](Screenshot.md)
- [Upscaling](Upscaling.md)
- [FrameGeneration](FrameGeneration.md)
- [HDR Display](HDRDisplay.md)
- [Screen Space GI](ScreenSpaceGI.md)
- [Screen Space Shadows](ScreenSpaceShadows.md)
- [Skylighting](Skylighting.md)
- [Subsurface Scattering](SubsurfaceScattering.md)
- [Hair Specular](HairSpecular.md)
- [Advanced Skin](Skin.md)
- [Sky Sync](SkySync.md)
- [Volumetric Shadows](VolumetricShadows.md)
- [Cloud Shadows](CloudShadows.md)
- [Shader Fixes](ShaderFixes.md)
- [Wind](Wind.md)
- [CS Editor](CSEditor.md)
- [Effects11](Effects11.md)

[upstream]: https://github.com/community-shaders/skyrim-community-shaders
