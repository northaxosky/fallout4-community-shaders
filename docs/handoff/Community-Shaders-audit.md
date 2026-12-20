# Community Shaders | Two-game engineering audit

**December 18, 2026 | Wave 1 complete - offline, cross-cutting review**

Five reviewers established each game's baseline. After the original Wave 1 reviewers were interrupted, surviving leads were checked directly. Eight focused Astra follow-ups completed the remaining cross-cutting review, including an independent challenge of earlier claims. No repository changes, game builds, live rendering, RenderDoc or hardware profiling. The findings apply to these snapshots, not necessarily later branches.

| Reference for source citations | Snapshot |
|---|---|
| F: Fallout 4 | [cc31b08b](https://github.com/northaxosky/fallout4-community-shaders/tree/cc31b08b09bc9d861efda7e90f1acf35c49d1b57) |
| S: Skyrim dev | [57a360dd](https://github.com/community-shaders/skyrim-community-shaders/tree/57a360ddf0886c62e3b3a5b674cdb21a162b2da2) |
| P: Shared source actually selected by Fallout 4 | [9bc9f948](https://github.com/northaxosky/community-shaders-shared/tree/9bc9f948e549d88b3d8e58b15cd4192ae62a55a8), via F `xmake\shared.lua:5-97` |

S is [58 commits ahead](https://github.com/community-shaders/skyrim-community-shaders/compare/13bad4cc5d1645225ce23d7fd8a1a0d40ea920d6...57a360ddf0886c62e3b3a5b674cdb21a162b2da2) of the Skyrim ancestor in P, not 58 commits ahead of the fork itself. The fork contains independent work. S and P were inspected as text snapshots, not complete installations.

## What to act on first

| Priority | Decision | Why |
|---|---|---|
| Fix at source | Correct the shared terrain height comparison (E). Bring Skyrim's receiver-normal fix into Fallout 4 via the shared dependency (A). | One defect affects both games. The other is already fixed in one. Both have numerical counterexamples. |
| Protect frame delivery | Recover Skyrim backbuffers after a rejected resize and bypass real frame work for test presents (F). Propagate Fallout 4 HDR failures (G). | All three paths can consume or expose a frame the caller did not intend. The triggering conditions differ. |
| Prove before shipping a change | Exercise Fallout 4's skipped-slot retirement (H) with a delayed consumer. Exercise Skyrim's cache clear during compilation (I) with a gated worker. | Host bookkeeping gaps are visible in code. Actual vendor timing and user-visible symptoms are not. |
| Reduce work and complexity | Make Skyrim specular history optional (1), prototype a direct scRGB output in Fallout 4 (8), and remove Fallout 4's duplicate target-creation hook (9). | These changes have identifiable resources, a pass or a whole hook to remove. |
| Measure before redesign | Profile shadow scheduling (10), prototype releasing indoor volumes (2) and specialize AO in phases (3). Defer shader-stage pruning (6) until actual requests are counted. | These can trade average savings for spikes, lost precision or another costly permutation. |

The practical lesson is to represent **what a pass actually produced and who still uses it**. A requested mode is not proof of a completed write. A skipped frame does not prove that an earlier reader finished. Apply this at the few boundaries that need it, not by adding a global state framework.

## How the games can help each other

1. **Move improvements in both directions.** Skyrim already has the receiver-normal correction and indoor probe release. Fallout 4 already has conditional specular history allocation and a bounded room map. Each saves the other project from starting over.
2. **Treat “off” as an output contract.** Disabled, unavailable, occlusion-only and full indirect lighting need different resources. Today the cheapest mode can still allocate and process the expensive mode's data. Preserve history that actually affects the picture.
3. **Give shader quality and architecture independent experiments.** A more selective history test and a cheaper grass contact search are credible changes to both implementations. Neither is a proven visual or frame-time win. Test against the existing algorithm before committing to either.
4. **Keep the two engines separate where constraints differ.** Share shader math and verification inputs where possible. Do not import another game's hook offsets, render ordering, room ancestry or user settings policy.

## Opportunity register

Sizes below are texture payloads from declared dimensions and formats, not measured resident memory, traffic or speedups. The cases use different settings and games; do not add them.

### 1. Allocate high-quality specular history only when used

**Skyrim: adapt Fallout 4's allocation policy. Both: check the shared shader contract. High confidence in allocation.**

Skyrim's experimental specular setting defaults off, yet setup creates two full-size, four-channel 16-bit float textures. At a 3840 x 2160 main target that is **126.56 MiB** (56.25 MiB at 1440p). Fallout 4 creates, clears and retires the pair as the setting changes, with optional views. The shared shader already specializes specular work.

This is not a two-line allocation guard. Skyrim's output accessor, disabled clear, history remap, GI and upsample all dereference the pair. Change them as one unit. Keep temporal reset on enable; compare off/on/off at all resolution modes and verify no stale first frame. Delayed allocation trades steady-state memory for a possible toggle hitch. Check overlap with [community-shaders/skyrim-community-shaders#2573](https://github.com/community-shaders/skyrim-community-shaders/pull/2573), open at review time, before investing in a large rewrite.

Challenge: the temporal remap still writes its specular output outside the `GI_SPECULAR` guard in S/P `features\Screen Space GI\Shaders\ScreenSpaceGI\radianceDisocc.cs.hlsl:156-165,178-196`. Explicitly specialize that write or verify an unbound output is safe. This is not exclusively a host change. Evidence: S `src\Features\ScreenSpaceGI.h:77,162-173`, `ScreenSpaceGI.cpp:443-457,524-551,769-775,866-874,943-950,1001-1006`, `src\Deferred.cpp:720-746`; F `features\ScreenSpaceGI\src\ScreenSpaceGI.cpp:147-171,367-369,441-460`.

### 2. Retire outdoor skylighting volumes after a sustained indoor stay

**Fallout 4: prototype, not a direct transplant. Skyrim: already implemented. High confidence in allocation; transition cost unmeasured.** Fallout 4's bindable probe accessor does not itself check interior status. A skipped capture is not proof that all possible readers are gone.

Fallout 4 creates five 256 x 256 x 128 single-mip volumes at 8, 1, 1, 4 and 1 bytes per voxel: **120 MiB**. Interior capture skips work but retains the volumes. Skyrim releases them after more than 60 interior frames, skips the map case, recreates outside and queues a clear. The shared shader has interior fallbacks.

Use Fallout 4's own interior classification. Separate allocation readiness from eligibility: its capture readiness currently checks `_probesReady` **before** classifying interiors. Simply resetting the pointers could strand the feature. Account for cached bindings, debug views, tiled lighting and raster consumers. Compare a long interior stay, repeated door transitions, a map visit and an open-sky city. Reject the change if exterior reacquisition stalls or produces stale light that outweighs the saving.

Evidence: F `features\Skylighting\src\Skylighting.h:185-190`, `Skylighting.cpp:166-170,192-211,236-259,366-381,447-470,862`; P `features\Skylighting\Shaders\Skylighting\Skylighting.hlsli:172,273,288`; S `src\Features\Skylighting.h:115`, `Skylighting.cpp:112-130,299-325`; Skyrim `33f371de28`.

### 3. Make ambient occlusion only a real low-cost mode

**Both: try the 73.79 MiB radiance portion first. Treat the color histories as a separate redesign.** Preserve Skyrim's debug viewer and Fallout 4's composition contract. Neither automatically stops reading those histories in AO-only mode.

Both presets turn off indirect lighting but leave blur on. Both skip radiance prefiltering yet retain radiance storage, paired luminance and chroma histories and color handling through later passes. At 4K, the two color pairs represent **189.84 MiB**; the temporary radiance target and five-level chain represent **73.79 MiB** more. This **263.63 MiB** is an inventory of candidate resources per game, not a guaranteed saving. Half- or quarter-size dispatch is not the same as allocating smaller textures.

First remove unused radiance storage from the GI-off path; Skyrim currently derives dimensions from `texRadiance`. Then evaluate an occlusion-only kernel path that omits color history reads/writes and gives composition explicit zero indirect light. **Do not just remove blur:** it also filters the temporal sample count, affecting future occlusion. Preserve that path or compare a cheaper scalar-only filter. Keep HQ specular preference stored, but derive effective work from actual consumers. Check AO-only after HQ, fresh startup, map transitions, re-enable and debug views. Compare resolved occlusion and history counts over a moving sequence, not one screenshot.

Evidence: S `src\Features\ScreenSpaceGI.cpp:99-105,343-354,443-551,685-688,707,887-905,968-1020`; F `features\ScreenSpaceGI\src\ScreenSpaceGI.cpp:98-101,174-215,377-410,493-524`, `package\Shaders\FO4\ScreenSpaceGIConsumer.hlsli:31-62,79-92`; S/P `features\Screen Space GI\Shaders\ScreenSpaceGI\blur.cs.hlsl:113-167`, `gi.cs.hlsl:355-414`.

### 4. Decide what makes a previous-frame lighting sample valid

**Both: shared algorithm experiment. High confidence in the disconnect; image benefit unresolved.**

Both hosts supply `NormalDisocclusion`. Both write encoded world normals beside depth. The actual history reader uses depth and reconstructed position; the normal comparison is commented out. The setting therefore cannot tune normal rejection. The later neighborhood clamp is not the same test. Separately, if all taps fail, the accumulated count is already zero, so halving it does not preserve half the old history as the comment suggests.

Compare the current filter with a soft, signed normal agreement weight on otherwise-valid taps. Evaluate thin moving surfaces, foliage, hair, specular edges and static noise. A hard cut can worsen shimmer. If normal weighting loses, remove the no-op setting with config compatibility and evaluate depth-only storage rather than continuing to encode normals by default. Check debug viewers and depth precision first. This is one decision, not a recommendation to do both.

Evidence: S/P `features\Screen Space GI\Shaders\ScreenSpaceGI\radianceDisocc.cs.hlsl:30-71,116-164,178-193`, `gi.cs.hlsl:338-339,355-400`, `common.hlsli:58-59`; S `src\Features\ScreenSpaceGI.cpp:35,343,749`; F `features\ScreenSpaceGI\src\ScreenSpaceGISettings.h:56`, `ScreenSpaceGI.cpp:266`.

### 5. Cull grass contacts once per tile before per-texel shape tests

**Both: prototype in the common algorithm; retain host-specific contact response. Research, not a measured speedup.**

The 512 x 512 field already cooperatively loads boxes per 8 x 8 group. It still tests every box at every texel. With 64 boxes that is **16,777,216** box tests before inner shape work. A tile broad phase could start with **262,144** tile/box tests plus per-texel checks for survivors. This is not a 64x speedup: dense overlap, barriers and local memory can erase the gain.

Use a compact group-local mask, not a new global buffer. Split or conservatively include tiles spanning the clipmap wrap. Continue updating recovery, previous height and newly exposed cells even on empty tiles. Keep a cheap path for one actor. On CPU, both hosts sort all candidate shapes before retaining at most 64 per box; only test bounded selection when counts actually exceed the cap. Preserve equal-radius behavior and do not truncate actors before excluding invalid roots. Compare sparse, crowded, all-overlapping and wrapping scenes against each game's own field. Fallout 4's eased press and Skyrim's immediate contact are intentionally different comparisons.

Evidence: S/P `features\Grass Collision\Shaders\GrassCollision\CollisionUpdateCS.hlsl:33-100`; S `src\Features\GrassCollision.cpp:12-14,221-330,548-557,607-609`; F `features\GrassCollision\src\GrassCollision.cpp:29-36,198-297,365-379,398-415`.

### 6. Avoid requesting graphics stages with no feature contribution

**Fallout 4: measure first. Skyrim: adapt the measurement, not the gate. Savings unproven.** Family and OG defines survive even without feature defines. A feature-on compilation passing does not prove interchangeability with the native stage.

Fallout 4 publishes a contributed-stage mask and checks it for compute. Graphics warm-up traverses supported stages, and binding can request both wrappers even if only the pixel stage contributes. The default Shader Fixes declaration pairs Sky, not every target. For its other graphics targets the corpus has **537 OG and 540 AE vertex rows**. These are opportunities to avoid requests, not counts of compiler invocations: the cache can collapse work.

Use one eligibility rule for warm-up, archive admission and draw-time lookup. Preserve graphics pairs, scoped defines and any target with an independent reason to replace the native stage. Compare unique recipes, actual compiles, wrapper creation and fallback behavior with Shader Fixes alone and with paired features. Do not narrow stock identity tests. Skyrim normalizes descriptors and generates additional permutations; measure duplicate effective requests after normalization, not raw enumeration.

Inventory: OG 313 deferred prepass + 102 water + 98 imagespace + 23 composite + 1 light = **537**. AE 315 + 102 + 99 + 23 + 1 = **540**. Matched local vertex source rows, excluding Sky.

Evidence: F `features\ShaderFixes\src\ShaderDefines.h:6-14`, `src\Render\FeatureShaderBindings.h:9-24`, `ShaderInjection.cpp:355-364`, `ShaderInjectionComputeBridge.cpp:69-78`, `ShaderInjectionVariants.cpp:119-140,177-219,241-270,487-538`, `ShaderInjectionBindings.cpp:496-533`, `ShaderInjectionCompileRequest.cpp:29-42,62-83`; S `src\Hooks.cpp:114-170`, `src\ShaderCache.cpp:1715-1881`.

### 7. Make port maintenance about behavior, not feature names or buffer sizes

**Both: keep a small contract at the shared boundary. Fallout 4: revise the comparison inventory before assigning feature work.**

Skyrim now extends distant water itself. Fallout 4's roadmap still describes HorizonFix as only companion-DLL integration. That historical exclusion does not decide whether Fallout 4 needs distant water extension. Compare horizon gaps and draw cost with Fallout 4's batched, material-aware LOD tiles. Conversely, see whether Skyrim's skirt can benefit from the Fallout 4 batching strategy. Skyrim's Wind is a shared gust service, not just tree animation. Evaluate coherent precipitation and foliage motion separately from the question of which trees need new geometry.

One concrete sync hazard: an old padding field now means `directionalLightEnabled` and HorizonFix was renamed to Extended Horizon. An unchanged byte count would not show what the new field means. Fallout 4 already checks reflected field names and offsets; use those checks and review changed **readers and producers** at pin updates. Skyrim packs the feature block in a C++ list. Compare its order to reflected shader fields. Do not introduce another hand-maintained schema or call this a current layout failure.

Evidence: S `src\Features\ExtendedHorizon.h:9-38`, `WindFeature.h:5-18`, `src\FeatureBuffer.cpp:32-78`, `features\Atmosphere and Fog\Shaders\ViewAtmosphere\Reflection.cs.hlsl:95,157,233`; S/P `package\Shaders\Common\SharedData.hlsli:505,533,664`; F `docs\FEATURES.md:51,77,103`, `docs\deviations\UnifiedWater.md:7-14`, `tests\ShaderABIChecks.cpp:46-68,138-177,269-321`.

### 8. Remove the encode/decode round trip on Fallout 4's linear scRGB output

**Fallout 4: prototype. Skyrim: retain encoded output where the display or provider consumes it.** On the 16-bit floating-point chain, Fallout 4 first writes a display signal using PQ or gamma, then immediately decodes it into linear scRGB. One direct-output variant could eliminate a full-screen dispatch and, if no other reader needs it, one RGBA16F surface (**63.28 MiB at 4K**). This is not a proposal to remove scene tone mapping, screenshot conversion or the encoded, interface-free input for frame generation.

Retain gamut clipping, SDR saturation, interface compensation, Windows white scaling and the 80-nit reference. Compare final floating-point pixels with bright saturated content, menu overlays, nondefault interface brightness, HDR on/off and display changes. Check rounding and clipping deliberately. Keep the current path if preserving its behavior makes another permutation costlier than the pass. Skyrim's own UI and provider composition has different ordering; no equivalent redundant round trip was established there.

Evidence: F `src\Render\PresentationHost.h:116`, `PresentationHost.cpp:221-245,428-445`, `IPresenter.cpp:13-31`, `HdrCompose.cpp:101-118`, `features\HDRDisplay\Shaders\HDRDisplay\PqToScRgbCS.hlsl:23-32`; P `features\HDR Display\Shaders\HDRDisplay\HDROutputCS.hlsl:95-123`; S `src\Features\HDRDisplay.cpp:1144-1163`, `src\Features\Upscaling\DX12SwapChain.cpp:238-255`.

### 9. Give render-target creation one owner

**Fallout 4: remove one detour. Skyrim: keep the target-specific approach unless a shared engine boundary is established.** Dynamic Cubemaps asks the core for three reflection format changes. HDR independently intercepts the same creation function for four menu/history targets. The core preserves descriptor tail bytes and arbitrates conflicts; HDR copies a descriptor and evaluates container status at creation. This proves duplicate ownership, not a broken hook chain.

Extend the existing core format request with a creation-time condition and verified one-time installation. Remove HDR's local detour. Retain the distinct policies: HDR requires the hook; reflections can warn and keep the original format. Simulate both registration orders, recreation with HDR off/on, rejected conflicts and install failure. Expect exactly one original call and an unchanged caller descriptor. Skyrim uses several distinct engine call sites; don't translate this into one universal hook there.

Evidence: F `src\Render\RenderTargetFormats.cpp:22-65`, `HookRegistry.h:88-95`, `features\HDRDisplay\src\HDRDisplay.cpp:45-75,205-212`, `features\DynamicCubemaps\src\DynamicCubemaps.cpp:215-220`; S `src\Hooks.cpp:1358-1373`, `src\Features\HDRDisplay.cpp:620-626`.

### 10. Schedule shadow work by what actually changed

**Both: terrain convergence experiment.** Each engine fixes a direction for a sweep, blends ordinary updates at 0.5 and dispatches another strip even when illumination is stationary. Measure how many completed sweeps reach a specified error bound at fixed sun and heightmap. Only then suspend stable work. Accumulate directional drift against the last accepted direction; always refresh on world, heightmap and time changes. Compare against continuous updates under frozen time, slow dawn and abrupt jumps. Avoid applying a deterministic stopping rule to stochastic sky samples.

**Fallout 4: separate maintenance from capture cost.** Batched occluder scene synchronization happens before the cadence decision and the capture timer. With default settings, once all four quadrants have 255 captures, a stationary camera can capture only once every eight frames while synchronization still runs. Measure skipped-frame cost separately. Defer only optional promotion or preparation; preserve detaches, delayed transforms and overflow recovery. Reject if capture-time spikes offset the benefit. Skyrim filters engine passes instead; the same scheduling change does not automatically apply.

Evidence: F `features\TerrainShadows\src\TerrainShadows.cpp:1024-1101`, `features\Skylighting\src\Skylighting.cpp:440-485`, `SkylightingSettings.h:16-17`, `Skylighting.h:103`, `src\Render\Occlusion\OccluderScene.cpp:305-346,470-493,744-759`; S `src\Features\TerrainShadows.cpp:381-467,484-509`, `src\Features\Skylighting.cpp:603-650,706-719`.

### 11. Simplify feature registration without adding another manifest

**Skyrim: consolidate the C++ roster if churn warrants it.** Feature type and instance recur across declarations, definitions and dispatch. Use one ordered C++ list for the repeated declarations and dispatch; do not silently change construction order. TruePBR dispatches first but is defined later. Preserve typed globals, non-roster helpers, stable settings names and distinct installation IDs. CMake already derives maturity and package membership, not runtime dispatch. Do not couple those policies.

**Fallout 4: keep existing discovery.** Folder discovery and self-registration already exist. The key array is lifecycle policy, including the ordering of Dynamic Cubemaps before Image Based Lighting. The standalone settings test intentionally does not link game objects. Do not generate its expected defaults from production or add a second registry merely to eliminate a fixture.

Evidence: S `src\Globals.h:8-147`, `Globals.cpp:74-116`, `Feature.cpp:244-296`, `CMakeLists.txt:305-413,465-511`; F `xmake.lua:13-18,226,339-356`, `src\Settings\FeatureKeys.h:9-43`, `src\Feature.cpp:101-118`, `tests\FeatureConfigTests.cpp:43-96`.

## Correctness and user-facing findings

### A. Fallout 4's pinned indirect-lighting normal correction cannot fire

**High confidence in the math. Visual severity unmeasured.** The pin tests `dot(viewVec, pixCenterPos) > 0` with `viewVec = normalize(-pixCenterPos)`. For a finite nonzero position the result is negative regardless of the normal. Skyrim now tests `viewspaceNormal` instead. This is existing upstream work, not a new discovery for Skyrim. Bring it through the shared sync, then compare front/back-facing surfaces, vegetation and hair. Fallout 4 prepares a special hair normal, so do not assume identical visual impact.

Evidence: [pinned kernel](https://github.com/northaxosky/community-shaders-shared/blob/9bc9f948e549d88b3d8e58b15cd4192ae62a55a8/features/Screen%20Space%20GI/Shaders/ScreenSpaceGI/gi.cs.hlsl#L118-L123) vs [Skyrim dev](https://github.com/community-shaders/skyrim-community-shaders/blob/57a360ddf0886c62e3b3a5b674cdb21a162b2da2/features/Screen%20Space%20GI/Shaders/ScreenSpaceGI/gi.cs.hlsl#L118-L123), commit `517965d2d1`; F `package\Shaders\FO4\ScreenSpaceGI\Prepare.cs.hlsl:27-35`.

### B. Skyrim can confirm an unsuccessful settings save

**High confidence in control flow.** Open the editor and use its feature settings Save button. `State::Save()` can return after a serialization failure or an unsuccessful atomic write without signaling the caller. `SaveAll()` still reaches `ConfirmSaved()` and shows a success toast for a user save with the editor open. Atomic replacement protects the old file; the problem is false acknowledgment, not evidence of truncation.

Return the result through the save coordinator; report partial success and preserve retryable changes. Force an unwritable destination, verify the previous file survives, the toast does not claim success and retry works. Fallout 4 already distinguishes live edits from persistence failure in its main path. Its separate weather editor has a narrower **unverified risk**: it tracks changed values but saves on completion or clear. Verify leaving the page mid-drag and retry after failure before adding another flush mechanism.

Evidence: S `src\CSEditor\FeatureSettingsWindow.cpp:190-201`, `src\SaveManager.h:21-28`, `src\SaveManager.cpp:28-36,54-60`, `src\State.cpp:976-999`; F `src\Feature.cpp:296-315,329-345`, `src\Host\HostClient.cpp:701-716`, `features\CSEditor\src\WeatherOverrideEditor.cpp:143-163`.

### C. Skyrim can assign room indices its lighting mask cannot represent

**High confidence in the representational mismatch; scene frequency unknown.** The host assigns new room and portal nodes an eight-bit index from map size. The shader tests four 32-bit words. If a gather reaches a 129th unique node, index 128 cannot pass that shader test for a strict light. At 257 nodes the narrowed index aliases zero. This does not establish a crash or that normal scenes reach either count.

Skyrim should bound the mapping before narrowing. Fallout 4 already caps it at 128 and returns `-1` for untracked rooms, bypassing that rejection. That choice favors extra light over missing light. Decide deliberately whether both games should use the same fallback. Exercise 127, 128, 129 and 257 unique nodes, existing entries after saturation and the unknown-room fallback. Keep engine-specific parent traversal separate.

Evidence: S `src\Features\LightLimitFix.cpp:327-362,660-703`, `LightLimitFix.h:103,513`; S/P `features\Light Limit Fix\Shaders\LightLimitFix\LightLimitFix.hlsli:69-85`; F `features\LightLimitFix\src\Clustered\StrictLights.h:20`, `StrictLights.cpp:37-73`, `features\LightLimitFix\src\LightLimitFix.cpp:335-342`.

### D. Skyrim clears outputs it then withholds

**High confidence in calls, cost unknown.** The deferred path calls `DrawSSGI()` whenever loaded. With the feature switched off, it clears four outputs, then `GetOutputTextures()` returns four nulls. Distinguish disabled from the enabled-but-unavailable and flat-map cases, where the accessor can still expose textures. Keep the vanilla occlusion policy and reset flag. Consider one clear on transition if needed for debug viewers, not repeated clearing on every disabled invocation. Fallout 4 already checks enablement before generation and current-frame production before binding. Check rapid toggle, shader compile failure, buffers visible in debug tools and map transitions.

Low priority: S `src\Features\ScreenSpaceGI.cpp:347-353` also exposes debug views. The clears are not necessarily invisible to every reader. Evidence: S `src\Deferred.cpp:362-364`, `src\Features\ScreenSpaceGI.cpp:757-776`, `ScreenSpaceGI.h:164-174`; F `features\ScreenSpaceGI\src\ScreenSpaceGI.cpp:286-297,441-460`.

### E. Inactive terrain layers change the blend between equally high active ones

**Both games. Reproduced numerically; fix upstream and carry through the shared pin.** The shared function explicitly tries not to sharpen an equal-height blend. It measures the range across all six slots, including unused slots initialized to zero. Fallout 4 pads its four inputs with two zeros. Skyrim supports six but often has fewer contributing. The two relevant shader files matched across the pin and dev.

For a 25:75 paint mix, the existing near-field smoothing gives the lighter layer 15.625%. Hold the two active layers exactly level with each other. Changing their common scaled height from 0.00099 to 0.00101 changes that share from **15.625% to 0.631%**. The active height difference is zero in both cases. Padding alone switches the sharpening exponent from bypass to 3; neither value clips. This reproduces the shader arithmetic, not an in-game image.

Compute height range over contributing layers, including genuinely flat, positive-weight materials. Do not exclude all zero-height samples. First correct the mask; evaluate a smooth transition separately if needed. Check nonzero relief, near/far transitions, scalar and four-tap paths and Skyrim's extra seam coverage.

Evidence: [shared function in Skyrim](https://github.com/community-shaders/skyrim-community-shaders/blob/57a360ddf0886c62e3b3a5b674cdb21a162b2da2/features/Extended%20Materials/Shaders/ExtendedMaterials/ExtendedMaterialsTerrain.hlsli#L57-L115), S/P `ExtendedMaterialsTerrain.hlsli:27-28,150-181,210-275`, `ExtendedMaterialsParallaxCore.hlsli:29-34,89-94`; F `package\Shaders\DFPrepass.hlsl:456-493,824-859`; S `package\Shaders\Lighting.hlsl:1348-1391`.

### F. Skyrim's frame-generation proxy can lose live buffers or consume a test frame

**Skyrim: two source-confirmed control-flow gaps. Fallout 4 already has relevant safeguards.**

- After validating buffer count, the proxy releases both cached backbuffers before the underlying resize. If that call fails, or the subsequent description query fails, it returns without restoring them or preventing the next copy. If the caller continues, the next real Present can use a null destination. Reacquire valid buffers on rejection or mark the chain unusable. Force a failed resize followed immediately by Present. Unsupported buffer counts rejected before releasing references are a separate, safe path.
- `DXGI_PRESENT_TEST` gates loading bookkeeping only. The proxy still runs frame preparation, copies, UI clearing and resets the prepared bit. It also returns `S_OK` after a successful underlying call rather than preserving a non-error status such as occlusion. Forward tests before frame work, including the outer overlay/reset path. A test between preparation and real presentation must preserve frame ID, UI, pending state and the underlying status.

Evidence: S [DX12SwapChain.cpp](https://github.com/community-shaders/skyrim-community-shaders/blob/57a360ddf0886c62e3b3a5b674cdb21a162b2da2/src/Features/Upscaling/DX12SwapChain.cpp#L175-L314), `src\Features\Upscaling\FidelityFX.cpp:141-150,237`, `src\Hooks.cpp:588-628`; F `src\Render\PresentationHost.cpp:448-463`, `D3D12FrameGenPresenter.cpp:836-861`.

### G. Fallout 4 can report an HDR frame written when no dispatch ran

**Fallout 4: high confidence in failure path.** `UpdateConstants` can fail. Both compose functions then return without writing. `ComposeDisplay` still hands back a surface and `ComposeToTarget` returns true. This can pass old or invalid contents to presentation or mark an interface-free input ready. Returning a null surface alone is insufficient: both presenters can skip their copy and still call Present.

Propagate success from constant upload through composition, frame preparation and presentation. Reuse the existing failed-frame path for the interface-free input. Inject failure separately into each dispatch and verify the frame is not labeled ready or presented as newly composed. Skyrim has a different composition chain; use the same behavioral check, not a direct port or allegation of the same defect.

Evidence: F `src\Render\HdrCompose.cpp:75-118`, `IPresenter.cpp:13-31`, `PresentationHost.cpp:370-376`, `D3D11FlipPresenter.cpp:72-90`, `D3D12FrameGenPresenter.cpp:528-551`, `TemporalPipeline.cpp:1696-1709`, `TemporalFrameGenerationInputs.cpp:397-413`; S `src\Features\HDRDisplay.cpp:1144-1163`.

### H. Fallout 4 can forget a pending frame-generation reader

**Host bookkeeping confirmed; actual GPU overlap conditional.** A submitted frame deposits a completion token for one of two slots. If a later real Present revisits that slot without acquiring inputs and without a new consumer, `MarkSubmitted(slot, nullopt)` removes the earlier token. A subsequent writer sees no recorded dependency. Successful pause removes tags and changes options; the host does not explicitly drain the independent retirement fence on this path. A provider guarantee or other queue ordering might still serialize the actual reader. No observed corruption is claimed.

Preserve an outstanding token on an empty submission unless acquisition or a proven drain consumed it. Do not introduce a global wait. Drive a slot through pending token, skipped capture, reuse below completion; require a queued wait. Controls: completed token, prior acquisition, TEST, retry and resize. For Skyrim the proxy uses different queue serialization; no matching slot defect was identified.

Evidence: F `src\Render\FrameGenerationOrchestration.h:84-139,227-297`, `D3D12FrameGenPresenter.cpp:382-417,599-606,660-683,710-735,778-800`, `TemporalFrameGenerationInputs.cpp:154-161,306-313,397-411`, `features\FrameGeneration\src\PresentationProviders.cpp:177-243`; S `src\Features\Upscaling\DX12SwapChain.cpp:249-305`.

### I. Skyrim's manual memory-cache clear can be undone by an in-flight worker

**Skyrim: high confidence in interleaving, no claim of visible corruption.** The settings button calls `Clear()` directly, unlike `Reload()` which joins dispatch and waits for workers. Clear drops maps, in-progress identities and counters. A worker already compiling can then insert the old blob and increment newly reset counters. Mutexes serialize individual writes, not the lifetime of a batch. Unchanged inputs may still produce identical output.

Test with disk cache off and one worker paused immediately before publication. Clear, release the worker and check for an unexpected hit and nonzero counters before any fresh request. Reuse the drained path for a simple fix if the pause is acceptable; otherwise isolate results and accounting by generation. Fallout 4 already separates handles across invalidations. An old handle can still complete after its generation check without repopulating the cleared map; that is not the same defect.

Evidence: S `src\Menu\SettingsTabRenderer.cpp:687-693,721-723`, `src\ShaderCache.cpp:1974,2447-2510,2635-2650,3590-3607,3671-3675,3942-3972,4049-4065`; F `src\Render\ShaderVariantCompilation.cpp:289-325,377-392`, `ShaderInjectionVariants.cpp:623-638`.

### J. An interrupted full terrain refresh can leave a mixed shadow field

**Fallout 4: conditional failure path.** On a populated field, a time jump starts a full in-place refresh. Each strip uploads constants separately. If a later upload fails, earlier writes survive, the next refresh stays pending, but `_shadowPopulated` can remain true. `IsShadowFieldReady` does not check the pending refresh. A reader may see strips from different sun directions until retry. This is separate from intentionally incremental ordinary updates.

Invalidate publication during full refresh and restore it only after completion, including already-bound consumers. Compare one temporarily neutral frame against the storage cost of staging a second field. Inject a failed upload after several successful strips. Skyrim also updates in place but uses a different buffer helper; the same failure behavior is unproven there.

Evidence: F `features\TerrainShadows\src\TerrainShadows.cpp:1024-1101,1234-1256,1275-1294`; S `src\Features\TerrainShadows.cpp:431-467,484-509`.

## Architecture, verification and evidence limits

**Engine and state.** Skyrim's post-water path explicitly checks identity; several render-target and paired shader calls in `Hooks::Install` are separate fixed-site installations. Fallout 4 already has grouped preflight for some call sites, not all detours. Inspect dependent groups as units and define a coherent native fallback for each. In particular, Fallout 4's Unified Water registers detours before later checks but defers terrain changes until resources are ready. That sequencing alone does not prove bad fallback. Verify a simulated failed dependency leaves the entire feature safe. S `src\Deferred.cpp:680-715`, `src\Hooks.cpp:1328-1370`; F `src\Render\EngineCallSite.cpp:97-271`, `features\UnifiedWater\src\UnifiedWater.cpp:66-110`.

**Rejected shortcut:** Fallout 4's eight-slot cleanup limit does not prove that an eleven-input dispatch leaks bindings. `ComputePasses` separately saves slots 8-15, clears the used views after dispatch and restores the preserved range. Skyrim's corresponding pass clears its eleven views explicitly. Do not impose a universal reset; verify the state expected by the next consumer. F `src\Render\ComputeScope.cpp:12-49`, `ComputePasses.h:35-62`, `ComputePasses.cpp:45-89`; S `src\Features\ScreenSpaceGI.cpp:814-835,1022-1030`.

**Verification improvements.** Fallout 4 should report changes to the set of reconstructed sources, not fail on all intentionally native rows. Skyrim should distinguish a new runtime compile failure from a known validator gap, then gate reliable cases. Use one intentionally missing owned shader and one invalid runtime variant as negative controls. Avoid counting tests or making every experimental variant a release blocker.

### Skyrim Wave 0 baseline

- **Inventory.** 47 registered features, 30 core and 17 optional. The 48th package directory is terrain heightmap data. Developer Tools hosts additional diagnostics. Scene Manager has independent persistence. The registration list is not the execution order of the renderer. S `src\Feature.cpp:60-189,244-296`, `CMakeLists.txt:303-399,1366-1405`, `src\Features\DeveloperTools.h:10-33`, `src\CSEditor\SceneManager\SceneManager.h:9-15`.
- **Coverage by purpose.** Lighting/shadows (10): Dynamic Cubemaps, Image Based Lighting, Interior Sun, Light Limit Fix, Linear Lighting, Screen Space GI, Screen Space Shadows, Skylighting, Volumetric Lighting, Volumetric Shadows. Sky (8): Atmosphere and Fog, Cloud Shadows, Exponential Height Fog, Physical Sky, Procedural Aurora, Procedural Sun, Sky Sync, Wind. Materials (6): True PBR, Extended Materials, Extended Translucency, Hair Specular, Advanced Skin, Subsurface Scattering. Terrain and vegetation (9): Grass Collision, Grass Lighting, Grass Optimizations, LOD Blending, Terrain Blending, Terrain Helper, Terrain Shadows, Terrain Variation, Tree Wind. Water/weather (5): Extended Horizon, Rain Refraction, Unified Water, Water Effects, Wetness Effects. Output (4): Effects11, HDR Display, Post Processing, Upscaling. Tools (5): CS Editor, Developer Tools, Performance Overlay, Scene Manager, Screenshot. One-to-one directory matching would miss nested components.
- **Execution.** Boot checks and feature manifests precede later callbacks that can still withdraw features. Deferred processing brackets engine draws, extends opaque targets and runs lighting/composition before water. Effects11 and Post Processing arbitrate tonemapping. Physical Sky requires Sky Sync and compatible post-processing mode. S `src\XSEPlugin.cpp:82-163,196-272`, `src\State.cpp:313-369,640-696`, `src\Deferred.cpp:206-321,343-375,430-496`, `src\Features\PhysicalSky.cpp:560-568,626-636`.
- **Compatibility.** Flat Skyrim SE/AE are the reviewed scope. Old VR branches are not proof of shipped support; `c9d7c0524f` removed VR support. External runtime libraries and executable behavior were not independently validated. Fallout 4's two executables and three address tables do not establish Skyrim behavior or verify Fallout 4 NG instructions.
- **CI.** [Skyrim PR run](https://github.com/community-shaders/skyrim-community-shaders/actions/runs/49430502542) is not the exact dev tree. Its [shader job](https://github.com/community-shaders/skyrim-community-shaders/actions/runs/49430502542/job/152154300274) passed 2,946 configured variants but reported 3 failures among 780 runtime variants. Missing filter defines were corrected; a [later job](https://github.com/community-shaders/skyrim-community-shaders/actions/runs/49529304935/job/152489317969) reported 786/786. The runtime command remains report-only in S `.github\workflows\_shared-build.yaml:193-207`. Exact-SHA hotfix staging results are not plugin validation. Fallout 4 [exact-SHA CI](https://github.com/northaxosky/fallout4-community-shaders/actions/runs/49076154827) passed its stock and feature suites; source ownership matters (`tests\StockShaderIdentityTests.cpp:91-111,358-417`).
- **History matters.** The fullscreen-composite reversal (`23af5f97e6`, `23e17f983b`) is not evidence that compute always wins. The platform constraint changed. Lighting and display modes evolved together (`2aefe968ca`, `4fe6cad85b`, `c9754e0229`). Shader compilation already has deduplication and persistent caching (`1358167d81`, `8a15ce9caa`, `2dd3dd2419`); measure work after reuse. Recently fixed output restoration and stale post-processing history (`e5eff375ef`, `0a2e7fa39c`, `832c36601a`) are controls, not open defects.

### Post-review field leads (Fallout 4)

**Confirmed wasted work condition, not an FPS attribution.** `features\DynamicCubemaps\src\DynamicCubemaps.cpp:221-223` gates cube demand on the switch, resources and injection readiness, but distant geometry demand only on `engine_cube_lod`. `src\Render\SkyReflectionCube.cpp:217-237,612-620,646` asks separately. `src\Feature.cpp:121-124` checks health, not the switch. Another consumer can therefore trigger extra geometry while Dynamic Cubemaps is live-off. Evaluate demand once per consumer and accept LOD only with that consumer's active request. Compare total versus LOD face counters with only Cloud Shadows demanding the cube. Skyrim's native driver does not establish equivalent behavior. This is independent of any reported Boston Sky Sync slowdown.

**Capture before diagnosis.** Silver decals retain reflection-related data despite a zero screen-space reflection mask. Separate authored and fallback probes, actual blend state, Live Environment and direct specular. For green Diamond City lighting, default mode 2 skips local projection and Fog Mix 0 bypasses tint. Check effective weather overrides and the sky cube first; test local feedback in modes 0/1 separately. See the home handoff for controls. The NG executable was added after Wave 0; native water update semantics remain unverified here.

### Coverage boundary

Wave 1 covered engine integration, GPU state, shader delivery, feature lifecycle, temporal correctness, CPU work, GPU algorithms and architecture. Follow-ups traced frame retirement, worker publication, hook ownership, shadow scheduling, display composition, registration, terrain blending and counterevidence to the original opportunities. All are bounded source reviews. A source inventory of direct `stl` call/vtable/detour template references counted 69 lines in F and 497 in S, falling to 68 and 216 excluding frame annotations. These are not live hook counts: helpers, generated sites, conditions and diagnostics differ. No architecture ranking follows from the raw totals.

Not established: a complete per-feature audit of all 30 and 47 registrations, runtime verification of every hook or provider, visual quality, measured latency or memory residency. The indexed sections above distinguish source findings, conditional exposures and experiments. No later wave or implementation was started.
