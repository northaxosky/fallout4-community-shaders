---
name: feature-development
description: Use when adding, porting, or changing a feature's lifecycle, settings, injected shaders, render hooks, telemetry, or debug views.
---

# Feature development

Work from the matching Skyrim Community Shaders implementation and the nearest existing Fallout 4
feature.

## Upstream parity

- A port matches upstream code and settings. FO4 translations stay small and exist only where the
  engine requires them.
- Parity targets upstream's intended look. When exact code looks different in FO4 (light balance,
  units, authored data), tune until the result matches upstream.
- A slice built on machinery that upstream lacks is an extension. `docs\FEATURES.md` holds the
  classification rules.
- Upstream is the specification. Pin its revision and audit every portable detail: algorithms,
  constants, settings with defaults and ranges, resource formats and dimensions, sampling, history
  and resets, lifecycle, scheduling, and every consumer.
- Identical HLSL still renders differently when a resource format, a history reset or the pass
  order differs. Audit those against upstream as well.
- Ported code keeps the meaning of upstream comments. Wording may be shorter.
- Each FO4 translation point gets one short comment stating what differs and why. Ported code gets
  no other comments.
- Visual features (lighting, shadows, fog, water, materials) need strict parity and translation
  comments.
- Mechanical features are ports by rules 1 and 4 of `docs\FEATURES.md`: RenderDoc, Performance
  Overlay, Remote Control, Upscaling and Frame Generation. Their code may differ from upstream
  freely and needs no translation comments.
- `community-shaders-framework` is a planned core shared by both games. It does not exist yet.
- Write portable behavior so it can move there unchanged. Put each unavoidable host translation
  behind an existing typed engine interface.
- Activation, ownership, persistence, UI and safety contracts belong to this repository. They
  never justify an algorithm change.

## Deviations

- The goal is the same feature as upstream: the same look, settings and behavior. Each difference
  is a deviation and carries a reason.
- `docs\deviations\README.md` defines the four kinds: Forced, Divergence, Pending and N/A.
- A Forced deviation exists because an FO4 engine or API difference leaves no alternative.
  FrameBuffer binds at b4 because the reconstructed engine shaders own b12.
- A Divergence is an FO4 design that upstream lacks. It is valid when upstream's approach works
  poorly in FO4, or when FO4 offers something Skyrim lacks.
- A Divergence states its cause in the game. Skylighting batches static occluders into a few
  indirect draws because the engine issued about 2,500 draws per capture in dense exteriors.
- The cause sets the size of the change. A wrong brightness gets a default or a constant. An
  engine path that cannot carry upstream's design gets a new design.
- Show the cause before changing anything.
- A Divergence that would also help Skyrim goes upstream as a general mechanism. An FO4-only
  setting is the fallback.
- Improvements are welcome. An idea that makes the feature faster, more stable or better looking
  in FO4 is a Divergence. Propose it with its reason.
- An improvement that changes the look ships as a setting whose default matches upstream, or goes
  upstream first. An unrecorded tweak to the default look breaks parity.
- "The adapter is missing", "the forward pass is not reversed" and "the hook is too late" describe
  unfinished work. Finish it before claiming parity.
- Unfinished work never justifies dropped coverage, a feature-specific setting or lower quality.
- `docs\deviations\<Feature>.md` tells an upstream developer what FO4 changed and why. Each row is
  one line holding the kind, the fact and the reason.
- Record output or user-visible differences, and upstream functionality that is N/A or pending.
- Leave out narrative, evidence chains, engine addresses, SHAs, pins, audit history, validation
  status and filed pull requests.

## Upstream bugs

- A bug found in upstream or shared code gets fixed at its source in the session that finds it.
- Pause the port, write the root-cause fix and open the upstream pull request
  (`upstream-contribution` skill). Then resume.
- An FO4-only fix leaves the bug in Skyrim, and the port then differs from its specification.
- A note, a TODO or a deviation row postpones the fix. None of them replaces the pull request.
- FO4 may carry the same fix ahead of the upstream pin. That needs no deviation row.

## Workflow

1. Pin the upstream counterpart. Inventory exact matches, mismatches, missing work and proven
   engine or API boundaries. Missing evidence counts as missing work.
2. Map every affected surface before editing: lifecycle, config, menu persistence, presets, shader
   staging, injection ownership, hooks, telemetry, debug views and tests.
3. Reuse the existing interfaces. A second settings, hook, shader-delivery or diagnostic path is a
   defect.
4. Validate against the pinned upstream behavior. Check rendering in game (`in-game-validation`
   skill). Use `runtime-render-diagnostics` when the failure depends on GPU state.
5. Update the feature's row in `docs\FEATURES.md` while it has one. A finished feature leaves that
   map. Update its `docs\deviations\<Feature>.md` file, and list a new file in
   `docs\deviations\README.md`. Add one line under `## [Unreleased]` in `CHANGELOG.md`.

## New feature

- Start from an existing feature. `features\LODBlending` is the smallest regular one without its
  own shaders. `features\VolumetricShadows` is the smallest with them.
- ShaderFixes is smaller but atypical. It is always loaded and has no enable toggle, settings
  section or menu page.
- xmake discovers `features\<Name>\src` and `features\<Name>\Shaders` by folder. Neither needs a
  build-file entry.
- Add the config key to `kAllFeatureKeys` in `src\Settings\FeatureKeys.h`. Activation follows that
  order.
- Add the same key to the feature list in `tests\FeatureConfigTests.cpp`. The test fails when the
  two counts differ.
- A feature derives from `cs::Feature` and registers itself through a static `AutoRegister`.
  `src\Feature.h` holds the contracts.
- `Configure()` has no side effects. Register hooks in `Load()` or `OnPostPostLoad()`. A
  render-thread callback never registers a hook.
- Create always-used GPU resources and compile shaders in `OnD3D11Ready()`. A large resource that a
  state leaves unused may wait for first use. Free it after a long time unused.
- A feature loads only when its TOML says `load = true`. ShaderFixes alone overrides
  `AlwaysLoaded()`, so it has no TOML section and only a compatibility rule turns it off.
- Scene overrides reach a feature through the lists at the top of `src\Settings\SceneOverrides.cpp`.
  Add it there when upstream's Scene Manager allows it, and exclude settings that recompile shaders.
- A feature that adds defines to stock shaders declares them in
  `features\<Name>\src\ShaderDefines.h`. The build collects those headers for the shader tests.

## Settings and shaders

- Settings are schema-driven. The plugin writes
  `Data\F4SE\Plugins\FO4CommunityShaders\FO4CommunityShaders.toml` on first launch.
- The package never ships that TOML, so an update keeps the user's file.
- A setting that upstream has keeps upstream's key spelling, such as `EnableGI` or
  `"Capture Frame Count"`. An FO4-only setting uses snake_case, such as `capture_target`.
- Activation and restart-only settings need a restart. Shader ownership and effect toggles apply
  live.
- Keep the preset, settings-persistence, telemetry and debug-view contracts.
- A stock-shader replacement needs configured ownership and post-freeze validation. Targets live
  in `src\Render\ShaderInjectionTargets.h`. Ownership lives in the TOML `[shader_ownership]` table.
- Never derive a stock hash.
- FO4 never replaces an upstream shader path. An unchanged upstream shader is consumed through
  `xmake\shared.lua`.
- A host translation goes under `Shaders\FO4\`, or into a small override in the shared repository
  (`upstream-contribution` skill).
- Ship a reconstructed engine source file only when the game can run one of its classes and a
  feature injects into it.
- A shader compiled at runtime through `cs::util::CompileShader` needs an entry in
  `tests\RuntimeShaderTests.cpp`. The entry lists every define its call sites select. The coverage
  guard fails on an unlisted entry file.

## Renderer safety

- Sample OM-bound resources inside `cs::engine::ComputeOMScope`. A separate `OMScope` must precede
  `ComputeScope`.
- Keep low-slot cleanup as narrow as it is. Use `CopyResourcePreservingOM()` to copy a bound
  resource.
- Owned shaders sample material textures (diffuse, normal, specular, alpha, detail) with
  `SAMPLE_MATERIAL` from `FO4\FO4ShaderData.hlsli`. LUT, noise, depth and explicit-LOD samples use
  plain sampling.
- Upscaling renders into a top-left region at render resolution until resolve. Preserve
  dynamic-resolution ratios, and restore every override on every exit path.

## Trace before finishing

- Settings run from TOML parse to live state, menu persistence, then presets or restart
  requirements.
- Hooks run from startup registration to the render-thread callback and its explicit failure
  behavior.
- Injected shaders run from registration to staging, the ownership gate and post-freeze validation.
- GPU work runs from resource readiness to dispatch or draw, cleanup and restoration, then disabled
  behavior.
- Telemetry reads only cached or atomic state. Debug views show production state and never
  control it.
- The host draws one collapsed Debug section per feature: views, `DrawDebug()` when `HasDebugUI()`,
  and profiling. A feature never places these itself.

## Validation

- Iterate with builds only. Before each commit, run the suites `AGENTS.md` lists for the change.
- After review fixes, rerun only the suites those fixes touch.
- Test live settings, affected debug views and telemetry in one stable scene.
- A claim about resource contents, bindings or pass order needs a RenderDoc capture.
- Account for every inventory item before claiming parity: exact match, evidenced host
  translation, or recorded tweak.
- A build, a define, an installed hook or a binding proves nothing about execution. Check that the
  intended consumer runs and matches upstream.
- Report runtime and performance results separately from offline validation.
