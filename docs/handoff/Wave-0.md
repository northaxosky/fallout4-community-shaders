# Wave 0 | Community Shaders audit briefing

**Offline audit briefing - December 18, 2026**

Snapshot: [cc31b08b](https://github.com/northaxosky/fallout4-community-shaders/tree/cc31b08b09bc9d861efda7e90f1acf35c49d1b57). Five independent GPT-6.3 Astra reviews: architecture, verification, engine, upstream and history. Read-only. No fixes or later waves started.

**Fallout 4 and Skyrim are both subjects of the audit.** Wave 0 established a Fallout 4 baseline and sampled its pinned dependencies. It did not establish equivalent coverage of Skyrim. The evidence below informs the investigation; it does not set its priorities.

## Mandate for every reviewer

Give equal attention to evaluating what exists and designing a better alternative. A feature with no correctness defects still deserves the second pass. Assess each area on seven dimensions:

| Dimension | Standard |
|---|---|
| Correctness | Identify broken behavior, fragility and assumptions that happen to hold today. |
| Architecture | Identify where responsibility belongs, where it is duplicated and what could disappear. |
| Rendering | Consider better visual results, stability in motion and consistency across scenes, not just parity. |
| Performance | Examine CPU, GPU, memory and compilation costs, including work that could be avoided entirely. |
| Feature quality | Start from the player or author's goal. Reconsider the algorithm, inputs, integration, defaults and controls. |
| Engineering quality | Judge clarity, idiomatic implementation, maintenance burden and whether complexity is proportionate to the problem. |
| Opportunities | Look beyond both implementations. Revisit old constraints, techniques neither project uses, overlooked native capabilities and improvements that span features. |

**Opportunity discovery is independent work, not a byproduct of finding bugs.** First describe the result worth achieving and the constraints that still apply. Then compare the existing approach with the strongest credible alternative, including removing work or retaining the current design. Seek out prior experiments and explain what has changed since they were tried. Age alone is neither a defect nor a reason to rewrite.

## Two-game coverage and decisions

1. Establish an independent Skyrim baseline at a recorded upstream `dev` commit, including its renderer, feature inventory, tooling and history. Reconcile both inventories by purpose, not folder name. Assign Skyrim-only and Fallout 4-only areas explicitly. Code absent from the shared manifest must not disappear from scope.
2. Discover opportunities from **each game independently** before comparing them. Upstream defines intended port behavior, not the limit of what either game can do. If both inherited the same design, agreement is not evidence that it is optimal.
3. For **every** candidate, give a separate verdict for each game: adopt, adapt, already addressed, not applicable, or unresolved. Cite the relevant implementation or missing evidence for each. If one game lacks the feature, consider whether the underlying technique solves a different problem there. Do not infer applicability from a common filename.
4. Separate the benefit from code ownership. An idea may help both games through different integrations. Identify what belongs upstream, what can be shared unchanged, and what should remain game-specific. Do not add a common abstraction just to make the implementations match.

Example, not a finding: a better hair-lighting model might improve both games. Evaluate the shading math in both, then assess Skyrim's forward inputs and Fallout 4's deferred material storage separately. A worthwhile shared model does not imply that Skyrim should inherit Fallout 4's extra render targets.

## What is established

Paths and lines refer to this snapshot. `R\` means `src\Render\`. Source establishes programmed behavior, not a trace of the running game. Challenge these claims with better evidence.

| Evidence | What it establishes | What it does not establish |
|---|---|---|
| [CI run 49076154827](https://github.com/northaxosky/fallout4-community-shaders/actions/runs/49076154827), `.github\workflows\pr.yml:83-187` | Exact commit passed 3 unit and 6 shader suites on Windows. Main also packaged and published; pull requests skip publication. | Not a cold compilation of every variant, an installed game, or a count of nine assertions. |
| `tests\StockShaderIdentityTests.cpp:91-111,199-206,358-417`; `xmake.lua:455-466` | For reconstructed sources the stock gate compares the hash of reflection-stripped bytecode with the reference. OG stock uses its historical compiler. Local source matching gives **3,164 of 3,794 OG** and **3,170 of 3,801 AE** table rows. | Those are inventory counts, not per-row CI logs. Rows without matching sources are skipped; many are intentionally native. A disappearing source can reduce coverage. The contributor check requires at least one owned row per declared target/stage, not every prior row. No NG identity table. |
| `tests\StockShaderIdentityTests.cpp:216-335`; `tests\ShaderABIChecks.cpp:220-255,315-338,656-676` | Combined contributions compile on OG and AE; isolated contributions on AE. Selected layouts, slots, debug options and required graphics pairs are checked. | Not every mixed subset, actual uploaded values, live-off behavior, tessellated pair interface or actual replacement selection. |
| `tests\RuntimeShaderTests.cpp:39-52,137-182,211-231`; `tests\ShaderTestCache.h:39-52` | A separate runtime shader matrix covers declared permutations; cached compilations can be reused after validation. | The matrix is maintained separately from live requests. Some ranges use endpoints. Presence of a file is not coverage of every runtime define. |
| `tests\FeatureConfigTests.cpp:43-95,430-444`; `tests\ShaderCacheTests.cpp:176-236,399-443,558-566`; `tests\AgilityBootstrapTests.cpp:19-38` | Settings transactions and parsing, cache invalidation and asynchronous publication, and D3D12 bootstrap on a software adapter have behavioral coverage. | The settings registry is assembled for tests. These suites do not exercise production feature discovery, vendor presentation or game hooks. |

## Where to trace behavior

1. **Startup and activation.** `src\XSEPlugin.cpp:54-131`, `src\Settings\FeatureKeys.h:9-43`, `src\Feature.cpp:497-617`. Configuration precedes activation. Startup `load` is not live `enabled`. Shader Fixes is the default-loaded exception. Dynamic Cubemaps precedes Image Based Lighting. ENB deactivates features, not the entire plugin. Missing DearModdingUI deliberately leaves headless operation (`src\Compat\Rules.cpp:73-74`, `src\Host\HostClient.cpp:137-181`).
2. **Registration to use.** `R\D3D11Bootstrap.cpp:129-193`, `R\ShaderInjection.cpp:241-382`, `R\ShaderInjectionVariants.cpp:241-308,649-668`. Separate declaration, runtime registration, post-freeze ownership, variant availability and actual binding. Stock fallback while compilation is pending can be intentional. Pixel draws and tiled compute have different checks (`R\ShaderInjectionBindings.cpp:481-534,564-633`; `R\ShaderInjectionComputeBridge.cpp:55-105,196-252`).
3. **Frame and draw ownership.** Swap brackets queued settings changes (`R\FrameBoundary.cpp:55-65`). Camera capture, shared data, canonical depth and lighting callbacks occupy different phases (`R\FrameBuffer.cpp:101-131`, `R\SharedData.cpp:209-264,427-469`). Priorities order callbacks within a hook, not all engine passes. Check immediate and recorded draws separately (`R\RenderHooks.cpp:276-341`).
4. **Off and failure paths.** Generic prepass callbacks and shared-data writers have different gates (`src\Feature.cpp:121-154,546-569`). Terrain blending replay is an explicit exception worth understanding (`features\TerrainBlending\src\TerrainBlending.cpp:148-165`). Inspect selective binding restoration, not blanket resets (`R\ComputeScope.cpp:23-49`, `R\ShaderInjectionBindings.cpp:641-688`). Presentation can retain resources when completion is uncertain (`R\PresentationHost.cpp:177-216`).

## Offline engine evidence

The offline review used Fallout 4 executables and matching Address Library maps. It did not use a live game, captures or an existing IDA database.

| Runtime | Executable | Matching Address Library | Stock reference |
|---|---|---|---|
| OG 1.10.163 | Present | 1,582,975 records | Yes |
| NG 1.10.984 | Added after baseline; file version confirmed | 594,329 records | No |
| AE 1.11.240 | Present | 652,306 records | Yes |

The three map files passed structural checks. Five selected IDs per map resolved. The prepass references in `R\Engine.h:337-353` matched all three maps and function starts in the two binaries available at baseline. **This is a sample**, not proof of function meaning, field semantics, or runtime compatibility. The NG executable is now available; its native water update still needs independent verification.

`R\EngineCallSite.cpp:97-271` already checks several instruction forms, destinations, grouped originals and expected bytes. Foreign-hook chaining is intentionally heuristic (`src\Utils\HookOwner.cpp:93-117`). Do not assume equal protection for ordinary detours or that a successful attach proves the right callback phase. Compare runtime-specific constant-group paths in `R\ShaderSubclassHooks.cpp:302,426-442` and alpha paths in `features\Upscaling\src\UpscalingAnchors.h:23-31`. Look for existing callbacks or native data that could replace extra passes.

## Upstream and local ownership

The [shared pin](https://github.com/northaxosky/community-shaders-shared/commit/9bc9f948e549d88b3d8e58b15cd4192ae62a55a8) includes Skyrim Community Shaders `13bad4cc` plus fork changes, including hair extraction and grass fixes. For Fallout 4 parity compare with the pin and [separate fork changes](https://github.com/northaxosky/community-shaders-shared/compare/13bad4cc5d1645225ce23d7fd8a1a0d40ea920d6...9bc9f948e549d88b3d8e58b15cd4192ae62a55a8) from FO4 changes. For Skyrim recommendations check the recorded upstream snapshot directly. Never substitute one baseline for the other.

- `xmake\shared.lua:5-97` selects individual files and whole directories. `xmake\shaders.lua:17-75` copies them unchanged alongside local files and rejects duplicate destinations. Directory imports can grow on a pin update. Local producers, scheduling, settings and consumers still determine output.
- Examples: shared grass kernel, local precision and dispatch (`features\GrassCollision\src\GrassCollision.cpp:37,156,363,415`); shared hair lobes, local deferred inputs (`features\HairSpecular\Shaders\FO4\HairSpecular\Lighting.hlsli:34-66`); shared indirect lighting kernels, local preparation and composition (`package\Shaders\FO4\ScreenSpaceGIConsumer.hlsli:28-79`).
- `docs\FEATURES.md:8-35` classifies behavior by slice, not shared line count. Completed features leave its roadmap. `docs\deviations\README.md:14-33` records material differences. Treat broad entries as starting points: line 25 groups pending celestial/shadow data, while `R\SharedData.cpp:137-153` already populates disc direction and shadow availability. Compare individual fields before calling anything missing.
- Wave 0 sampled pinned shared and CommonLibF4 sources remotely. For a local build use `scripts\fetch-submodules.ps1` and the SDK setup in `CONTRIBUTING.md`, not a blanket recursive checkout.

## Fallout 4 coverage inventory

Each Fallout 4 feature directory has one primary group below. The examples are prompts, not assignments, priorities or limits on discovery. They do not cover Skyrim's inventory.

| Primary feature directories | Interaction to investigate | Improvement question |
|---|---|---|
| `HairSpecular`, `VanillaPBR`, `ExtendedMaterials`, `SubsurfaceScattering`, `ShaderFixes` | Prepass material data through direct and indirect lighting | Can better material resolution or reuse avoid extra targets without disturbing normals or light classification? |
| `GrassCollision`, `LODBlending`, `TerrainBlending`, `TerrainVariation`, `MotionVectorFixes` | Geometry replay, deformation, previous frame and disabled paths | Can the same deformation feed visible and motion paths with less duplicated logic? |
| `ScreenSpaceGI`, `Skylighting`, `DynamicCubemaps`, `IBL` | Ambient composition, capture freshness and history reset | Can these consumers share a validity rule without erasing genuinely different update schedules? |
| `LightLimitFix`, `ScreenSpaceShadows`, `TerrainShadows`, `VolumetricShadows`, `CloudShadows`, `SkySync` | Forward, deferred and tiled consumers; sky, shadow and grid readiness | Where can native inputs or an existing pass replace duplicate computation? |
| `UnifiedWater`, `WaterEffects` | Material identity, waterline mask, render vs display resolution | Can one owner supply consistent inputs before and after upscale? |
| `Upscaling`, `FrameGeneration`, `HDRDisplay` | Final scene, user interface, presentation, resize and last GPU reader | Which resource-lifetime rules can be shared across providers without weakening failure handling? |
| `CSEditor`, `RemoteControl`, `PerformanceOverlay`, `RenderDoc`, `Screenshot` | Menu and remote mutations, telemetry, headless operation, capture boundaries | Can editing and diagnostics share state transitions without putting more work on every draw? |

Cross-cutting owners must also cover `src\` lifecycle, engine wrappers, shader injection/cache, frame state, world data, compatibility, settings, host/API, capture and telemetry; `package\Shaders\` consumers; and tests, build, staging, SDK delivery and packaging. Do not assume a feature-folder review covers them.

## Historical cases to use as controls

These are fixed or retired approaches, **not open bugs**. The history review sampled 2,243 reachable commits; it did not inspect every diff.

| Ask the reviewer to explain | Relevant commits |
|---|---|
| Why leaving writable targets bound, failing to restore them, and clearing too many slots can all break unrelated rendering | `368a69e8`, `1b761cdd`, `feb9407d` |
| Why a self-consistent old shader baseline could be wrong, and what the newer independent stock reference changed | `d9fac1b1`, `5eb13bc3`, `59982e3c` |
| Why producer completion is not the last reader's completion, and how a deliberate wrong-fence control distinguishes them | `972762ae`, `200f6cbc`, `d6fe9168`, `8a1cb1f5` |
| Why a valid host sky cube does not guarantee fresh cloud occlusion, yet discarding it on every camera jump can also be wrong | `1584bdb5`, `1511eba9`, `f0e0b588` |
| Why a presentable frame and a complete interface snapshot are different, especially for cursor and overlays | `62b756a0`, `5fa98f13`, `b179c913` |

## What the next waves should deliver

Keep a ranked **opportunity portfolio** alongside the defect backlog so that a large improvement is not buried by small, easy-to-prove bugs. Include simplifications and research bets. Rank by benefit to players, creators or maintainers in each game, cost, risk and evidence. Do not count two games benefiting as two independent discoveries.

For each candidate: describe the current result and why it matters, the alternative, both game verdicts, ownership, what can be removed, trade-offs, and the smallest comparison that could disprove the recommendation. Keep predicted performance and visual gains separate from measurements. If evidence requires a live frame, say so. No findings quota.
