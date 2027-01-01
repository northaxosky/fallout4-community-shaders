# Features

Classification of every upstream Skyrim Community Shaders feature
for Fallout 4, with port order. Per-feature deviation records live in [deviations](deviations/README.md).

## Classification

A feature is split into **slices**: separable passes, effects or shader paths with a named upstream boundary.
Each slice is classified; a feature is **port**, **extension**, **mixed** (port slices plus an extension
remainder), **N/A** or **superseded**.

1. Non-visual tooling and diagnostics are always ports.
2. A visual slice is a port when it keeps upstream's algorithm and design. Translation never makes it an
   extension: hook anchors, logical render-target/slot mapping, cbuffer layouts, consumers in reconstructed
   stock shaders, data FO4 already produces read through a typed accessor, calibrated defaults, toggles,
   diagnostics, and relocating an upstream datum (same meaning) into a different FO4 container.
3. A visual slice is an extension when FO4 needs machinery upstream does not have: a new datum or transport
   across passes (typically because upstream shades forward and FO4 is deferred), an authoring/asset/metadata
   pipeline, a replaced engine subsystem, or an FO4-original algorithm.
4. Upscaling, FrameGeneration and the motion vector fixes in Shader Fixes are ports (doodlum FO4 release lineage).

Stock-shader reconstruction and missing reverse engineering are port work, not extension reasons.
`*` marks a port slice that is conditional on a named RE question. N/A means the problem is absent or FO4
already does it natively. Superseded means another upstream feature replaces it: upstream switches it off
while that feature runs (in code or in that feature's default preset), folds its settings into its own
pipeline, a merged upstream PR deletes it, or the other covers the same need and makes it redundant. FO4
ports only the replacement, and never the replaced feature while waiting for it. A slice whose only
consumer is another feature ports with that consumer, with no menu feature of its own.

## Map

Status: **Pt** partial, **NS** not started, **Substrate** shipped in the shared substrate rather than as a feature;
finished features leave the map. Payoff and effort cover all port slices.

| Feature | Verdict | Port slices | Extension / N/A slices | Status | Payoff | Effort | Conf. |
|---|---|---|---|---|---|---|---|
| Atmosphere and Fog | Port | Shared froxel volume, grid/sampling settings, local-shadow preparation, post-water composite, reflection medium and sky SH; FO4 ports all with Physical Sky | — | NS | H | M | Med |
| Atmospheric Optics | Superseded | — | Superseded: upstream turns its halos and coronas off while Physical Sky runs | — | L | — | High |
| [CS Editor](deviations/CSEditor.md) | Port | Weather picker, lock, transition length and easing, time controls, weather panels and feature overrides by weather; weather editor (ambient, stars, wind, transitions, precipitation and thunder timing, lightning color, rain density and box size), cell lighting and lighting template editors, light editor, color palette, editor window with free camera; rarely used parts pending | Superseded: godray editor and the weather editor's sky, sunlight, fog, clouds and effect lighting (Physical Sky and its default preset), imagespace and lens flare editors (Post Processing), the rest of the precipitation editor (Real Rain). N/A: Skyrim VL noise fields | Pt | H | L | High |
| [Cloud Shadows](deviations/CloudShadows.md) | Mixed | Layer-cube producer, DFLight directional receivers, Water sun specular, lit Effect sun term; cloud self-shadowing ports with Physical Sky's vanilla cloud relighting, its only consumer | Ext: particle sun term. N/A: legacy VL consumer, BSParticleShader (never drawn) | Pt | H | L | High |
| [Dynamic Cubemaps](deviations/DynamicCubemaps.md) | Port | Capture/filter/inference, water, Vanilla PBR environment source, Skylighting/IBL-specular providers | Superseded: Creator tool, authored sentinel/reflectance selection, FO4 material workflow (TruePBR) | Pt | H | S/M | High |
| [Effects11](deviations/Effects11.md) | Port | `.fx` host and effect chain, color correction, weather selection, presets, overlays, editor, sky, fog, direct light, water and volumetric rays | N/A: ENB binary compatibility | Pt | H | L | Med |
| Exponential Height Fog | Superseded | — | Superseded: Physical Sky's shared volume stops its standalone renderer and takes its fog layers. N/A: standalone analytic fog (FO4's native height fog) and volumetric sun (GFSDK godrays) | — | L | — | High |
| [Extended Materials](deviations/ExtendedMaterials.md) | Mixed | Object POM with height pyramid trace, warping fix, terrain POM/height blend (height from `_s` alpha); terrain virtual texture pending | Ext: sun parallax soft shadows (done). Superseded: complex envmask material (TruePBR). N/A: point-light parallax shadows | Pt | H | M | Med |
| Extended Horizon | Port | Far water skirt past the LOD map edge, far-plane depth fold in the water VS, depth of field, reflection, SSAO and sky consumers*; conditional on a visible gap at the FO4 coast | — | NS | L | M | Low |
| Extended Translucency | N/A | — | N/A: FO4 never forward-renders lit alpha-blended world geometry; vanilla has no translucent lit fabric | — | L | — | High |
| [Better Grass](deviations/GrassOptimizations.md) (Grass Optimizations) | Mixed | Distance, frustum and Hi-Z culling per instance, density thinning, edge fade | Ext: indirect submission from the engine's own instance buffers (done), object clipping (done), far clumps from LOD models or built from each grass mesh (done) | Pt | H | L | Med |
| [HDR Display](deviations/HDRDisplay.md) | Port | HDR10 output container and settings, native tonemap unclamp, UI brightness, sun gain, DLSS-G and FSR-G transport | AutoHDR ports with Effects11 or Post Processing color grading | Pt | H | L | Med |
| [IBL](deviations/IBL.md) | Port | Environment SH, sky SH*, ambient/fog/effect consumers, occlusion integration, specular IBL on TruePBR pixels | N/A: static IBL, world-map toggle, ENB | Pt | H | L | Med |
| Interior Sun | Port | Two-sided shadow casters, interior shadow distance, AI light raycasts, window shadows through mapped windows and detected openings | N/A: sun shadow forcing (FO4 renders `0x900` interiors natively), portal caster culling (previs covers it) | Pt | L | M/L | High |
| [Light Limit Fix](deviations/LightLimitFix.md) | Mixed | Forward cluster grid, strict lights, ISL attenuation, radius/lifetime, gameplay luminance, effect and water consumers, clustered light count visualization, local shadows for shadow-casting lights, TOML authoring (relocated LIGH fields), editor, diagnostics | Ext: derivation of unauthored lights from native falloff. N/A: surface clustered shading (native tiled) and its Light Limit and Strict Lights Count views, particle lights (no FO4 content), local shadow scheduler (no FO4 shadow-caster cap), Shadow Mask view (no FO4 shadow mask) | Pt | H | M | High |
| Linear Lighting | N/A | — | N/A: linearization (FO4 is linear), ENB; shared-color compatibility lives in the substrate | Substrate | L | — | High |
| [LOD Blending](deviations/LODBlending.md) | Port | Terrain/object LOD brightness-gamma, terrain/grass vertex-color removal | N/A: snow-LOD | Pt | H | S | High |
| [Performance Overlay](deviations/PerformanceOverlay.md) | Port | FPS/VRAM/frame/draw diagnostics, A/B comparison, history plots, FG timing labels, overlay styles, shader-family switches; captured TEST columns pending | — | Pt | H | M | High |
| Physical Sky | Port | Atmosphere LUTs, aerial perspective, sky dome, vanilla cloud relighting, volumetric clouds and storms, procedural sun disc, moon disc, Exponential Height Fog's layers in the shared volume, the volume's Terrain Shadows, Cloud Shadows, Light Limit Fix, IBL and Skylighting inputs; needs Sky Sync and Atmosphere and Fog; upstream's Post Processing-mode gate is a translation point (FO4 is always linear) | N/A: Secunda (FO4 has one moon) | NS | H | L | Low |
| Post Processing | Port | Camera effects, color grading/LUT, vignette, bloom, glare/flare, physical lens, exposure, DoF, motion blur at the HDR-to-LDR tonemap attachment | N/A: imagespace debug view and mode switch | NS | M | L | Low |
| Procedural Aurora | N/A | — | N/A: FO4 has no vanilla aurora; its aurora slot hosts only radstorm and MQ203 sky effects, so upstream's `Aurora*` ribbon test never matches | — | L | — | High |
| Procedural Sun | Superseded | — | Superseded: Physical Sky's procedural sun disc | — | L | — | High |
| [Real Rain](deviations/RealRain.md) | Port | Refractive drops with sized fall speed on Effect `ENVCUBE_RAIN`, extra engine draws for density, wind drift and gusts, eight-light drop lighting, Dynamic Cubemaps reflections when that feature runs, rain shells and storm curtains; lightning light pending with Physical Sky | N/A: Effects11 `[RAIN]` preset control, Rain Refraction settings migration | Pt | M | L | Med |
| [Remote Control](deviations/RemoteControl.md) | Port | DevBench C-ABI bridge; feature, settings, inspection, frame-recording, shader-cache and RenderDoc and screenshot capture and NvPerf and dev-flag tools and events | — | Pt | H | M | High |
| [Scene Manager](deviations/CSEditor.md) | Port | Folded into CS Editor: time-of-day, interior and location scopes; presets hold them | — | Pt | M | M/L | Med |
| [Screen Space GI](deviations/ScreenSpaceGI.md) | Port | AO, GI, temporal, specular GI, vertex AO (relocated), provider wiring; non-cube specular adapters held until upstream PR #2573 (diffuse-only SSGI, specular in a new SSR feature) merges or closes | — | Pt | H | M | High |
| [Screen-Space Shadows](deviations/ScreenSpaceShadows.md) | Port | Bend raymarch, contact shadows for local lights, direct/back visibility, tree/alpha/secondary receivers, preview/telemetry | — | Pt | H | M | High |
| [Screenshot](deviations/Screenshot.md) | Port | SDR PNG, aspect crops, async save, clipboard, scene-only capture, HDR PNG through HDR Display | N/A: crop editor and preview, SDR BMP | Pt | M | S | High |
| [Shader Fixes](deviations/ShaderFixes.md) | Mixed | Upstream sky fix: depth-tap occlusion of the sun glare (Sky VS) and the lens flare visibility pass (LensFlare). Landscape seam fix: land quads borrow up to 2 neighbor textures and blend over 3 vertices. Rule-4 motion vector fixes: previous transforms for player updates, sequence positioning, frozen frames and LOD, and the previous grass gust | Pending: seams against unloaded cells. Ext: FO4-original fixes for vanilla shader bugs: ambient-gradient NaN in DFLight (ambient and character-light paths) and DFTiledLighting; rough-diffuse divide-by-zero NaN in DFLight and DFTiledLighting; negative vertex color `pow` NaN in Effect; reflective falloff effects whose normal the mesh rotation turned twice; zero-exponent `pow` NaN and first-person shore fringing in Water; OG motion-blur taps collapsed by integer division in ISMotionBlur; invalid sphere-map normals decoded as NaN in the image-space readers (ISSAORawAO, ISSSLRPrepass) and DFComposite; opaque-hair strand direction clamped to positive components by the UNORM MRT3 (biased in DFPrepass, decoded in DFLight and DFTiledLighting; DFComposite and SSGI keep the vanilla value); unbounded second hair lobe capped in DFLight and DFTiledLighting; output-identical perf: DFTiledLighting skips lights that add zero, DFLight skips the sun BRDF in full shadow; engine fixes: the worldspace wetness cube lost to the eye cube on cell reload; distant land triangles split at cell borders, so the 230-unit drop under loaded cells no longer pulls down the ground outside them. Owns DFPrepass, DFComposite and Effect, so all three compile with the substrate by default | Pt | M | S | High |
| [Skin](deviations/Skin.md) | Mixed | Detail normal/color, default dual-lobe, fuzz, wet-skin film from rain, sweat and water line per actor, extra wetness and droplet noise, [material files](authoring/skin.md) per skin texture with controls, wet and detail maps, head material key* (FO4 composites each face's diffuse, normal and specular per character), character files, light transmission from a thickness map, skin editor | Ext: per-pixel skin profile transport to DFLight | Pt | H | L | Med |
| [Skylighting](deviations/Skylighting.md) | Port | Probe capture/update, visibility consumers, shadow-visibility lobes | N/A: map-menu b6 zeroing | Pt | H | S | High |
| [Sky Sync](deviations/SkySync.md) | Port | Alternate sun path, moon casting*, dawn/dusk + godray dimming, celestial transitions, sky north override | N/A: Skyrim compat checks | Pt | M | M | Med |
| [Subsurface Scattering](deviations/SubsurfaceScattering.md) | Mixed | Separable and Burley on native class-5 skin, per-draw Human/Base profile, character light | — | Pt | H | M | Med |
| [Terrain Blending](deviations/TerrainBlending.md) | Port | Objects take the ground's material at their base: the land draws again over marked object pixels, up to 12 units high and 2,048 units away | — | Pt | H | L | Med |
| Terrain Helper | N/A | — | N/A: Extended Materials terrain POM reads `_s` alpha height | — | L | — | High |
| [Terrain Shadows](deviations/TerrainShadows.md) | Port | Height-field producer, world receivers, time/transition events, secondary/remaining receivers, diagnostics | — | Pt | H | L | High |
| [Terrain Variation](deviations/TerrainVariation.md) | Port | Landscape stochastic sampling, landscape-textured meshes, height/PBR coherence | — | Pt | H | M | High |
| Tree Wind | N/A | — | N/A: distant trees are merged with buildings into meshes that hold no tree data; near trees already sway | — | L | — | High |
| [Unified Water](deviations/UnifiedWater.md) | Port | Optical distance blend, distant terrain tile generation/lifetime, cache UI, material identity fix | FO4-specific requirement: preserve vanilla placed-water distance rendering. N/A: Skyrim world flowmap | Pt | M | S/M | Med |
| [Upscaling](deviations/Upscaling.md) | Port | SR/native AA, DR/RCAS/reflection/depth consumers, masks, underwater chain, FG/UI/Reflex, frame limits, installed DLL versions | — | Pt | H | L | High |
| [Vanilla PBR](deviations/VanillaPBR.md) | Extension | — | FO4-original gloss/intensity mappings, deferred direct GGX, and the Dynamic Cubemaps live cube inside the native envmap formula, based on upstream PR #2332; a glass material for blended reflective effects | Pt | H | M | High |
| Volumetric Lighting | Extension | — | Ext: native GFSDK godray controls and output-relative resolution for interiors (`feat/volumetric-lighting`). Superseded: exterior and moon godrays (Physical Sky's shared volume; its default preset turns exterior Volumetric Lighting off). N/A: upstream feature (targets Skyrim's froxel VL, which FO4 lacks) | NS | M | M | Med |
| [Water Effects](deviations/WaterEffects.md) | Port | Exterior caustics, interior heights*, debug, water parallax (height from water-normal alpha); secondary caustics pending | N/A: FLOWMAP parallax (no FO4 flowmap path) | Pt | H | M | High |
| [Wetness Effects](deviations/WetnessEffects.md) | Port | Shelter, puddles, shore wetness, ground ripples/splashes, water-surface rain ripples, wall rain flow, wet albedo | N/A: weather accumulation (native global wetness), flowmap ripples (no FO4 flowmap path) | Pt | H | M | High |

[FrameGeneration](deviations/FrameGeneration.md) is a FO4-only rule-4 port feature. Two upstream
features are covered without a row: Developer Tools (mechanical) by [RenderDoc](deviations/RenderDoc.md) and [Remote Control](deviations/RemoteControl.md), and Terrain Shadows -
Heightmaps by [Terrain Shadows](deviations/TerrainShadows.md), which ships five FO4 worldspace heightmaps.
[Grass Collision](deviations/GrassCollision.md), [Volumetric Shadows](deviations/VolumetricShadows.md),
[TruePBR](deviations/TruePBR.md) and [Wind](deviations/Wind.md) are finished.

## Slice notes

- **Parallax (Extended Materials / TruePBR).** Height is the `_s` alpha of FO4 parallax packs, a relocated
  upstream datum. The host admits `_s` formats with alpha; the shader rejects unmipped maps and maps whose
  last mip averages alpha 1. Terrain shares Terrain Variation's UV offsets.
- **Subsurface Scattering.** Replace FO4's fixed second-composite blur with upstream separable/Burley on
  native class-5 eligibility and a per-draw Human/Base profile from race keywords; never stack both.
- **Light Limit Fix.** Opaque surfaces keep FO4's native tiled lighting (625 lights, 127 per tile). Forward
  consumers (Effect, Water) read a clustered grid of every nearby light, with
  portal-strict lights bound to rooms. Shadow-casting lights light effects and water through a per-light
  local shadow copied from the engine map right after it renders (opt-in).
- **Grass.** Grass wind/collision/placement is already reconstructed in `DFPrepass.hlsl`; remaining stock
  grass variants are port work. Grass Collision replaces `CollideGrass` (four engine colliders); never stack both.
- **Physical Sky.** Its shared volume draws shadowed sun shafts, and upstream's default preset turns exterior
  Volumetric Lighting off. Open: turn the GFSDK sun godrays off or dim them while Physical Sky runs.
- **Shadow receivers.** Water has no refraction sun term and takes shadows on its sun specular only; particles
  draw through Effect PARTICLES, so upstream's particle shadow consumer needs an FO4 sun term (extension).
- **Effects11.** Runs preset `.fx` files at the cinematic tonemap draw. The sky hook grades direct light before the game converts it to linear color. Range and dithering controls for game godrays remain unsupported.

- **Cinematic passes.** Post Processing and Effects11 share the HDR-to-LDR draw. Only one can replace it at a time.

## Port order

Port a Release upstream feature, core or optional, when FO4 has its engine path, neither vanilla nor CS-FO4
covers it and no upstream feature supersedes it; for an upgrade of a vanilla effect, port only the delta. Partial
features' pending slices are in rows and deviation records.

**Later**
- Physical Sky with the shared Atmosphere and Fog volume and Exponential Height Fog's layers (L): upstream beta.
- Interior Sun (M/L): `feat/interior-sun`; lands with window shadows.

## Extension slices

Planned: geometric specular AA at `DFPrepass`'s gloss write (lands any time). Not planned: LLF vanilla
glow-card particle lights; blended hair. Candidates: Grass Optimizations renderer; Cloud Shadows particle
sun term.
