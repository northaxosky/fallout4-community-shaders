# Deviations from upstream

Differences between the FO4 port and [Skyrim Community Shaders][upstream], one file per feature.
Only output, user-visible behavior and unported or N/A upstream functionality are recorded.
Classification rules live in [FEATURES](../FEATURES.md#classification).

| Kind | Meaning |
|---|---|
| Forced | A FO4 engine difference leaves no alternative. |
| Divergence | FO4-specific design or behavior upstream lacks. |
| Pending | Upstream functionality not ported yet. |
| N/A | Upstream functionality with no FO4 counterpart. |

## Cross-cutting

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | World shading in forward `Lighting` passes | Deferred prepass, light, composite and tiled families (`DFPrepass`, `DFLight`, `DFComposite`, `DFTiledLighting`) host the consumers | FO4 world draws emit no forward BSLighting passes |
| Forced | FrameBuffer at b12 | FrameBuffer binds at b4 | Reconstructed engine shaders own b12 |
| Forced | Single perspective depth | One R32_FLOAT canonical world-projection depth at t17 | Native depth combines first-person and world projections |
| Forced | Ambient SH projects sRGB-decoded DALC axis colors | Axis colors decode with power 2.2; vanilla ambient replays from b7 DALC rows | Native lighting evaluates DALC with power 2.2 |
| Forced | Linear Lighting is optional | Shaders always compile with `ENABLE_LL`; b6 publishes identity diffuse decode and no pi on sun radiance | FO4 deferred HDR and sun inputs are already linear |
| Divergence | b7 LLF block; zero `cubemapCreatorSettings` semantics | One FO4-only 208-byte b7 holds debug-view state, `DeltaTime`, per-feature enable flags, DALC rows, the sun disc direction and Vanilla PBR settings; b6 `cubemapCreatorSettings` stays zero | Single-substrate ABI |
| Forced | `Util::IsInterior()`: interior cell, or `kNoSky`/`kFixedDimensions` worldspace | `engine::IsInterior()`: interior cell, `kNoSky`, or `Sky::mode != kFull`; shared by Skylighting, Dynamic Cubemaps | FO4 sets `kFixedDimensions` on open-sky worldspaces such as Diamond City |
| Pending | FrameParams (except y), celestial/HDR/map/shadow fields | Zero or absent; FrameParams.y is 1 | No FO4 source is consumed yet; y selects the clustered grid's screen UV |
| Forced | Effect lighting reads `input.WorldPosition` and `ExtraFlags` | Position rebuilt from `SV_POSITION` and depth; `InWorld` is published per draw in a b8 descriptor | FO4 `BSEffect` PS has no world position or per-draw flags |
| Forced | Skyrim point-light term in `Effect.hlsl` | FO4's four-light term stays for draws outside the world or without a built light grid; world draws replace it with the clustered term | FO4 `PerGeometry` layout |
| Divergence | Lit effects always take scene sun and ambient | Only while an effect-lighting consumer (Skylighting, Terrain, Volumetric or Cloud Shadows, IBL) is enabled; otherwise stock `DLightColor` | Reconstructed Effect stays stock unless a loaded feature consumes it; a live-disabled consumer matches unloaded |
| Divergence | Stock shader families | Effect, DistantTree and Sky are replaced for feature consumers; Utility, Particle, BloodSplatter and Lighting stay stock | No current feature consumes the stock ones |
| Forced | Startup shader compilation blocks the main thread at `kDataLoaded` | The main menu holds Continue, Load and New Game behind a spinner until compilation ends; loads that bypass the menu are not held | FO4 presents on the main thread, so blocking it freezes the window |
| N/A | Shadow Caster Flag Fix | | FO4's shadow-map pass list already skips geometry without Cast Shadows |
| N/A | Region Light Emittance Fix | | FO4 blends the current weather at full weight, so the missing previous weather carries none |
| Divergence | `D3D11CreateDeviceAndSwapChain` requests `{ 11_1 }` only | Native creation requests `{ 11_1, 11_0 }`; host-owned presentation still requires `11_1` | Feature-level 11.0 GPUs crashed at startup |

## Features

- [Frame Annotations](FrameAnnotations.md)
- [Light Limit Fix](LightLimitFix.md)
- [Vanilla PBR](VanillaPBR.md)
- [WaterEffects](WaterEffects.md)
- [Unified Water](UnifiedWater.md)
- [Performance Overlay](PerformanceOverlay.md)
- [Terrain Shadows](TerrainShadows.md)
- [LOD Blending](LODBlending.md)
- [Terrain Variation](TerrainVariation.md)
- [Terrain Blending](TerrainBlending.md)
- [Extended Materials](ExtendedMaterials.md)
- [Dynamic Cubemaps](DynamicCubemaps.md)
- [Image Based Lighting](IBL.md)
- [RenderDoc](RenderDoc.md)
- [Remote Control](RemoteControl.md)
- [Screenshot](Screenshot.md)
- [Upscaling](Upscaling.md)
- [FrameGeneration](FrameGeneration.md)
- [HDR Display](HDRDisplay.md)
- [MotionVectorFixes](MotionVectorFixes.md)
- [Screen Space GI](ScreenSpaceGI.md)
- [Screen Space Shadows](ScreenSpaceShadows.md)
- [Skylighting](Skylighting.md)
- [Subsurface Scattering](SubsurfaceScattering.md)
- [Sky Sync](SkySync.md)
- [Volumetric Shadows](VolumetricShadows.md)
- [Cloud Shadows](CloudShadows.md)
- [CS Editor](CSEditor.md)

[upstream]: https://github.com/community-shaders/skyrim-community-shaders

## Upstream bugs

- `Common/FrameBuffer.hlsli` clamp helpers bound X to a texel-edge clamp but Y to the raw ratio, which may read past the bottom edge of reduced-resolution allocations; needs investigation.
- HDR Display: the `hdrPeakNits` struct default is 800 while restore-defaults uses 1000.
- HDR Display: `bUse64bitsHDRRenderTarget` is set at `kDataLoaded`, after the renderer has created its targets.
