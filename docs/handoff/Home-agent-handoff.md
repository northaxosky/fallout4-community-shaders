# Community Shaders | Home agent handoff

**Checkpoint: 2026-12-20. Temporary handoff only. Do not merge.** Save the three documents before closing the PR and deleting its branch. Resume implementation from current `main`, not this handoff branch.

[Wave 0](Wave-0.md) records the baseline. [Wave 1](Community-Shaders-audit.md) contains the findings and source references. Since the audit, [6256fbc0](https://github.com/northaxosky/fallout4-community-shaders/commit/6256fbc0bdec6d70b89240475dad5e93aae37dd7) landed the test build improvements. All nine suites passed locally. The rendering changes below remain proposals, not shipped fixes or in-game results.

## Resume here

Read the target repository's current instructions and contributing guide. Check for newer commits, existing fixes, open PRs and a more recent handoff before starting. Preserve unrelated changes. If implementation branches already exist, review and validate their exact heads instead of rebuilding the same fixes. Record any change of base. Verify the personal account and author/committer identities before writing. Never merge, publish a release or change shared main on the strength of this document.

| Repository | Audited revision | Role |
|---|---|---|
| [Fallout 4](https://github.com/northaxosky/fallout4-community-shaders/commit/cc31b08b09bc9d861efda7e90f1acf35c49d1b57) | `cc31b08b09bc9d861efda7e90f1acf35c49d1b57` | Host; target main |
| [Shared](https://github.com/northaxosky/community-shaders-shared/commit/9bc9f948e549d88b3d8e58b15cd4192ae62a55a8) | `9bc9f948e549d88b3d8e58b15cd4192ae62a55a8` | Exact dependency used by Fallout 4; see `xmake\shared.lua` |
| [Skyrim](https://github.com/community-shaders/skyrim-community-shaders/commit/57a360ddf0886c62e3b3a5b674cdb21a162b2da2) | `57a360ddf0886c62e3b3a5b674cdb21a162b2da2` | Upstream dev; personal fork `northaxosky/skyrim-community-shaders` |

Upstream is ahead of the fork's merged Skyrim ancestor, but the fork carries independent fixes. Do not replace the fork with dev. For every change check both games, separate shared math from host integration and avoid redoing work already upstream.

## First reviewable changes and acceptance criteria

| Scope | Problem and change boundary | What would prove or disprove it |
|---|---|---|
| Both: Extended Materials | In `ExtendedMaterialsTerrain.hlsli`, `ProcessTerrainHeightWeights` computes contrast over six slots, including unused zero heights. Exclude noncontributing layers, not real flat layers. Fix at source, not in Fallout 4's adapter. | For 25:75 paint, full near-field smoothing, equal active scaled heights 0.00099 then 0.00101, the smaller share currently flips from 15.625% to 0.631%. It should stay stable. Check genuine differential relief, four/six layers, seam coverage and a moving near/far transition. |
| Fallout 4: receiver normals | Skyrim commit `517965d2d1` already corrects `gi.cs.hlsl` testing the view vector instead of the normal. Bring in the existing fix through the shared workflow; don't file it twice. | Compare flat, back-facing and foliage surfaces plus hair. Isolate from unrelated dependency changes. |
| Skyrim: presentation | `src\Features\Upscaling\DX12SwapChain.cpp` releases cached buffers before resize and does not reacquire on rejection. Test presents also consume frame work. | Force rejected resize then normal Present. Require valid destinations or a clean error. Insert a test Present between preparation and real Present: preserve UI, prepared flag, frame ID and status. Check outer hooks. |
| Fallout 4: output validity | `src\Render\HdrCompose.cpp` can return without dispatch while `IPresenter.cpp` and `PresentationHost.cpp` report a surface or success. Follow both presenters and the interface-free frame-generation input. | Inject failed constant uploads separately. No stale output may be marked fresh. Compare HDR on/off and normal, pause and loading frames. |
| Fallout 4: frame-generation synchronization | `PresentInputReuseGate::MarkSubmitted` can erase a pending token on an empty submission. Host state is known; actual overlap is conditional. | Gate the consuming queue. Pending token, no capture on slot reuse, subsequent write below completion must still wait. Control: already complete, prior acquisition, test present, retry and resize. Do not add a global stall. |
| Skyrim: cache and settings | `ShaderCache::Clear` can admit a worker from the old batch. `SaveManager::SaveAll` can confirm a failed `State::Save`. Keep these independent. | Gate one worker before publication with disk cache off; clear and release. Confirm no obsolete hit or new-batch accounting. Force unwritable settings: preserve the old file, no false success, retry works. |
| Conditional edge cases | Skyrim `LightLimitFix.cpp` can assign index 128 to a 128-bit room mask. Fallout 4 `TerrainShadows.cpp` can keep a partially refreshed field published after a later strip fails. | Exercise capacity boundaries and reuse after saturation. Force failed upload mid-refresh on a previously valid field; verify neutral or complete output until retry. |

## Keep improvements separate from fixes

- Skyrim: conditionally allocate specular history like Fallout 4. At 4K the pair represents 126.56 MiB. Include disabled clears, debug views, remap shader writes and toggles. Check [community-shaders/skyrim-community-shaders#2573](https://github.com/community-shaders/skyrim-community-shaders/pull/2573) before redesigning the pipeline.
- Fallout 4: consolidate duplicate render-target format hooks while preserving HDR's creation-time condition and distinct failure policy. Separately prototype outdoor probe release (120 MiB) and direct linear scRGB output (one pass and potentially 63.28 MiB at 4K). Compare door transitions, open-sky cities, UI, saturation and display changes. These are allocation estimates, not speedups.
- Both: assess occlusion-only radiance storage before color-history redesign. Preserve temporal counts. Measure stage requests after deduplication before pruning. Leave grass tiling, history weighting and shadow convergence experimental until measured.

## Deferred home investigation: SkyReflectionCube

The user flagged this as an addition. Evaluate replacing custom camera, scene and face scheduling in Fallout 4 `src\Render\SkyReflectionCube.cpp` with native `TESWaterReflections` updates. Existing code already uses `BSCubeMapCamera`. Compare [the pinned Skyrim reference](https://github.com/northaxosky/community-shaders-shared/blob/9bc9f948e549d88b3d8e58b15cd4192ae62a55a8/src/EngineFixes/WaterReflectionCubemapFix.cpp), which constructs dynamic reflections without a water material. Do not assume its layout or initialization is safe for Fallout 4.

After reading the supplied `fo4-native-reflection-cubemap.md`: **retain the current driver by default**. The report's comparison revision differs only in the raster-state helper in this file. Constructor, update and face-render addresses match the three local Address Library maps, not independent disassembly. The NG executable is now present (file version 1.10.984.0); independently verify its native water update. The report says native Update calls the same camera Click, changes camera origin, requires water-system locking, can build an empty scene under shipped settings and restores culling asymmetrically. Turning on native water reflections can introduce competing writers. No inherent speedup is established.

Check two narrower improvements at home first. `SkyReflectionCube.cpp:535-562` resets all pending sides on a scene change then takes the lowest set bit. Repeated resets can starve faces; test fast movement and weather transitions against the four-frame Cloud Shadows window. `PublishedCube::Update` copies only changed faces but generates mips through a whole-cube view. Compare per-face filtering with the same resolution and scene, measuring GPU time and output. Any throttling must respect host gap invalidation and face freshness. Revisit native scheduling only with 1.10.984 evidence and live comparisons of material, waterless, static-map, culling, sky, LOD, Cloud Shadows and lighting consumers. Not an unattended rewrite.

## Additional Fallout 4 field reports

- **Confirmed demand mismatch.** With Dynamic Cubemaps loaded but switched off, its `wantsLod` can remain true while Cloud Shadows or Image Based Lighting supplies `wantsCube`. See `DynamicCubemaps.cpp:221-223`, `SkyReflectionCube.cpp:217-237,612,646` and `src\Feature.cpp:121-124`. Require the same consumer to request both. Hold resolution and camera fixed. With only Cloud Shadows demanding the cube, total faces should advance but LOD faces should not. Then restore Dynamic Cubemaps and check both LOD settings. Sky Sync is not a cube consumer; do not assign the reported Boston slowdown to this. Compare frame times, caster counts and terrain-shadow refreshes across matched sun transitions.
- **Silver blood and puddles: unconfirmed attribution.** Compare the same decal with stock, Live Environment and direct specular changes independently. `DFComposite.hlsl:3420-3429,3768-3781` retains probe-related fields with a zero screen-space reflection mask. Capture the actual variant, blending and explicit versus fallback environment first. A fallback map is not a wetness flag. Preserve intended grazing reflections and matte dry surfaces; do not classify by color.
- **Diamond City green ambient or fog: unconfirmed attribution.** Inspect effective weather values first. `ImageBasedLightingSettings.h:22-24` defaults to mode 2 and zero fog mix. `ImageBasedLighting.cpp:141-148,225-229` skips local projection in that mode but still projects the sky. Compare vanilla, sky, local, combined ambient and fog separately. Test distant geometry in the sky cube, possible feedback only in modes 0/1, and old environment data after a reset as separate hypotheses.

## Home validation and publishing

Use an isolated mod-manager profile and known save. Keep baseline and candidate separate. Use the repository's in-game validation instructions before launch. Record exact game runtime, mod list, display mode, GPU/driver, resolution, feature settings, candidate commit and shared pin. Change one thing at a time. Reproduce failures with the individual change before testing any combined build. Mark unavailable game versions or vendors untested.

For Fallout 4, follow [CONTRIBUTING.md](../../CONTRIBUTING.md) for Visual Studio 2026, vcpkg, the short package path and an isolated install. Use `pwsh scripts\fetch-submodules.ps1`, `pwsh scripts\fetch-sdks.ps1`, `xmake f -m releasedbg -y`, then `xmake -y FO4CommunityShaders`. Before a push, run these in order:

```powershell
xmake test -g unit --output-on-failure
xmake build -g shaders
xmake test -g shaders -j 1 --output-on-failure
```

Never bump `plugin_version`. Follow Skyrim's own build and feature-version policy. An offline pass does not substitute for in-game validation.
