---
name: shared-sync
description: Use when merging upstream Skyrim Community Shaders dev into community-shaders-shared, moving the FO4 pin, and auditing the new upstream commits for FO4 ports.
---

# Shared sync

A sync merges upstream `dev` into shared `main`, moves the FO4 pin and audits every new upstream
commit. Read the `upstream-contribution` skill first. It covers the repositories, the divergences
FO4 keeps and the pull request rules.

The merge runs in a clone of `northaxosky/community-shaders-shared` that has upstream as the
`upstream` remote. Pushing its `main` needs write access to that repository.

## 1. Merge upstream into shared `main`

```powershell
git fetch upstream dev
git ls-remote upstream refs/heads/dev
git merge --no-ff -m "chore(upstream): merge <sha8>" <sha>
```

- `ls-remote` confirms the tip. An `upstream/dev` ref in another clone can be stale.
- Merge on a clean `main`.
- A feature `.ini` `Version` conflict takes upstream's value.
- Accept an upstream deletion unless `xmake\shared.lua` lists the path.
- Keep the divergences that `upstream-contribution` lists.
- A shared defect that breaks the FO4 build gets its own `fix(<scope>)` commit on shared `main` and
  an upstream pull request. A shadowed variable under `/W4 /WX` is one example.

## 2. Pin locally and fix contract breaks

```powershell
git -C extern\community-shaders-shared fetch --depth=1 <shared clone path> main
git -C extern\community-shaders-shared checkout FETCH_HEAD
```

- The submodule must be initialized first. In an empty submodule folder, `git -C` acts on the FO4
  repository.
- Build the plugin against the new pin before auditing.
- FO4 compiles only the shared files that `xmake\shared.lua` lists.
- Shared C++ can gain a host hook such as `NvPerf::Host::*`. Implement it once on the existing FO4
  mechanism, as `features\RemoteControl\src\NvPerfHost.cpp` does.
- Shared C++ can gain a consumer contract such as `Profiler::KeepActive`. FO4 callers honor it
  through one FO4 wrapper, here `cs::render::profiling::KeepActive`.
- A `FeatureData` change gets mirrored in `src\Render\SharedFeatureData.h`. A `SharedData` or
  `PerFrame` change gets mirrored in `src\Render\SharedDataLayout.h`.
- Both mirrors carry fields, offset asserts and a size assert. `tests\ShaderABIChecks.cpp` gets the
  same update.
- A field whose producer FO4 has not ported stays zero.

## 3. Audit every new commit

```powershell
git log --no-merges --format="%h %s" <old pin>..<new pin>
git log --no-merges --format="%h %s" <old pin>..<new pin> -- src/Features src/EngineFixes package/Shaders
```

- Run both in the shared clone. The first lists every new commit. The second lists the commits to
  upstream host C++ and Skyrim engine shaders.
- FO4 reimplements that code. It compiles only the `src/Features/*` and
  `package/Shaders/Common/*` files that `xmake\shared.lua` lists.
- Every commit gets one verdict: ABSORBED, PORT or NA.
- ABSORBED means the commit changes only files FO4 consumes, no FO4 copy duplicates the logic, and
  no contract that FO4 C++ drives changed. Search the changed identifiers in `features\`, `src\`
  and `package\`.
- PORT means FO4 reimplements the logic, in `features\<Name>\`, `package\Shaders\FO4\` or
  reconstructed engine HLSL.
- PORT also covers a consumed shader that changed a contract FO4 C++ drives: `numthreads` or
  dispatch shape, defines or variants, bindings, buffer sizes, or cbuffer fields.
- The `FeatureShaderCompile` suites catch field, size and slot changes in the cbuffers and bindings
  that `tests\ShaderABIChecks.cpp` lists.
- No test checks `numthreads`, dispatch shape, unlisted bindings or define meaning. Check every
  dispatch and bind site by hand.
- NA means FO4 lacks the feature or the engine path. Cite the `docs\FEATURES.md` row.
  The record also says whether FO4 should adopt it. The user decides on each such commit.
- A fix pin may already carry a commit. `git log -- extern\community-shaders-shared` lists every
  pin.
- A PORT lands with the sync. An NA or a divergence gets its line in `docs\FEATURES.md` or
  `docs\deviations\`.
- Add a `docs\FEATURES.md` row for each new upstream feature. Delete each Pending row in
  `docs\deviations\` that the sync resolves.
- Rebase the sync on the FO4 default branch before the audit and again before landing. Recheck each
  NA whose feature landed in between.
- For a long list, run the audit with the Workflow tool.

The workflow runs three phases on each batch of about 30 commits, split by area:

1. **Audit.** One read-only agent gets the verdict rules above. It returns one record per commit:
   sha, verdict, reason, adopt.
2. **Second read.** A fresh agent gets the same rules and the batch's NA commits as sha and title
   only. It reads each whole diff and returns the same record. It never sees the first one.
3. **Settle.** One agent gets the commits whose verdict or adopt answer differs, with both records,
   and decides each from the code.

- The workflow fails when a listed sha has no record.
- The ports stay outside the workflow. They edit overlapping files and share one build.

## 4. Land

- Each port is one commit, titled `fix(<scope>): ...` or `perf(<scope>): ...`.
- `StockShaderIdentityTests` compiles each reconstructed stock shader with features off and
  compares its hash with the stock tables in `tests\data\`. A port into one of those shaders goes
  behind its feature define.
- The pin commit is `chore(shared): pin upstream dev <sha8>`.
- Run the full `xmake test --output-on-failure` and format the touched files.
- A render-path port needs an in-game check before a release (`in-game-validation` skill).
- Both repositories are public. Ask the user before pushing.
- Push shared `main` first, then the FO4 default branch. A pin always points at a pushed commit.
