---
name: upstream-contribution
description: Use when a fix belongs in community-shaders-shared or upstream Skyrim Community Shaders, or when opening an upstream pull request.
---

# Upstream contribution

## Repositories

- Upstream is `community-shaders/skyrim-community-shaders`. Its default branch is `dev`. `main`
  holds the last minor release, and patch releases ship from `hotfix/X.Y.x`.
- `extern\community-shaders-shared` is `northaxosky/community-shaders-shared`. Its `main` merges
  upstream `dev` from time to time. It adds FO4 host hooks and fixes still pending upstream.
- `extern\CommonLibF4` pins `main` of `Dear-Modding-FO4/commonlibf4`. The `commonlibf4-ids` skill
  covers changes to it.
- A submodule pin always points at a pushed commit. A local-only commit breaks every other
  checkout.

## When

- A defect in shared code, or in code ported from upstream, gets fixed at its source in the
  session that finds it.
- The upstream pull request replaces any note, TODO or deviation row about the bug.
- FO4 may run ahead of the pin with a fix that upstream receives. That needs no deviation row.

## A fix in shared code

1. Fix it in the shared repository on a branch from `main`. Push it to `main` of
   `northaxosky/community-shaders-shared`. It needs no pull request.
2. Apply the same diff on a branch from upstream `dev`, and open the upstream pull request.
3. After the shared push, move the pin here as `<type>(<feature>): pin <summary>`, for example
   `fix(ssgi): pin HQ specular from lobe coverage`. The commit carries the `CHANGELOG.md` line.
   A plain resync with upstream is `chore(shared): pin upstream dev <sha8>`.

- Upstream `dev` and shared `main` use the same file layout, so one diff applies to both.
- A fix in code that only upstream holds needs step 2 alone.

## Upstream pull request

```powershell
gh pr create -R community-shaders/skyrim-community-shaders --base dev --head <fork owner>:<branch>
```

- Branch from `upstream/dev` in a fork, and push the branch to that fork.
- The title is a short `type(scope): summary`. Upstream's `CONTRIBUTING.md` requires conventional
  commit titles.
- The description gives the root cause and the fix in two short paragraphs at most.
- A code comment is one short line, added only when the code needs it.
- The fix addresses the root cause.
- Bump `Version` in `features\<Feature Name>\Shaders\Features\<Feature>.ini`. The format is
  `major-minor-patch`, for example `4-3-3`. A fix raises patch, and a feature raises minor.
- Upstream folder names contain spaces, for example `features\Screen Space GI\`.
- Upstream's own `CONTRIBUTING.md`, `AGENTS.md` and `.claude\CLAUDE.md` decide anything this file
  leaves out. The version rule comes from `tools\feature_version_audit.py`.
- Ask the user before pushing a branch or opening a pull request.

## Divergences FO4 keeps in shared code

Upstream does not carry these seven. A sync from upstream keeps them. `git diff upstream/dev main
--stat` in the shared repository lists the current set.

- Skylighting's `UpdateProbesCS.hlsl` takes a `SKYLIGHTING_SUN_CASCADES` define with a default of
  2. FO4 passes 3.
- `Profiler` carries `RecordExternalSample` and `TimerResult::external` for FO4's D3D12 timings
  from `cs::render::D3D12GpuTimer`.
- `Common\FrameBuffer.hlsli` takes a `FRAMEBUFFER_REGISTER` override. FO4 passes b4.
- Cloud Shadows' `CloudShadows.hlsli` takes a `CLOUD_SHADOWS_SUN_DIRECTION` override.
- Dynamic Cubemaps' `CaptureCommon.hlsli` and `DynamicCubemaps.hlsli` carry a prepared-capture
  path and register overrides.
- Performance Overlay is split, with `CircularBuffer.h` and `DrawCallRow.h` added.
- Grass Collision's `CollisionUpdateCS.hlsl` and `GrassCollision.hlsli` ease presses in and out
  (`PressTime`) and follow a smooth press direction.
