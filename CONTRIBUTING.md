# Contributing

Keep changes focused and preserve existing behavior. Rendering changes need in-game
validation as well as a successful build.

`AGENTS.md` holds the project rules, and `.claude\skills\` holds one workflow per task. Coding
agents load both, and they apply to every contributor.

## Requirements

- Windows x64
- Visual Studio 2026 with the Desktop development with C++ workload
- [xmake](https://xmake.io)
- [vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set, checked out at or after the
  baseline pinned in `xmake.lua` (`git pull`, then `bootstrap-vcpkg.bat`)
- Deep checkout paths: set `XMAKE_PKG_LOCALDIR` to a short directory so vcpkg packages install
  outside `build\` and stay under the Windows path limit
- [Git](https://git-scm.com/) and [Git LFS](https://git-lfs.com/)
- PowerShell 7 (`pwsh`)

## Clone

```powershell
git lfs install
git clone https://github.com/northaxosky/fallout4-community-shaders.git
cd fallout4-community-shaders
pwsh scripts\fetch-submodules.ps1
```

Use this script instead of `--recursive`: it keeps `community-shaders-shared` shallow without its unused
Skyrim dependencies, fetches `bethesda-devbench` shallow and non-recursively (only its `include/` API is
used), fetches CommonLibF4 recursively and Streamline without its unused nested FidelityFX-SDK, and pulls
LFS assets.

## Upstream sync

`.claude\skills\shared-sync\SKILL.md` holds the procedure: merge upstream `dev` into
`community-shaders-shared`, move the submodule pin and audit the new upstream commits.
`.claude\skills\upstream-contribution\SKILL.md` covers a fix that belongs upstream.

## Stage SDK runtimes

SDK runtime binaries are staged, not committed. Run the staging script after cloning,
whenever `scripts\sdk-manifest.psd1` changes, and after `extern\Streamline` moves:

```powershell
pwsh scripts\fetch-sdks.ps1
```

Streamline comes from the `northaxosky/Streamline` release tagged with the short SHA of the
`extern\Streamline` pin; that fork releases every `main` push. The script records the commit in
the staged folder's `.sdk-stamp.json`, and the build fails when it differs from the pin.
The script also stages the OG-era `d3dcompiler_47.dll` (6.3.9600.16384) into
`build\tools\` for the OG stock identity test; it is never packaged.

## Configure and build

Builds may install automatically. Use an isolated destination for development:

```powershell
Remove-Item Env:\XSE_FO4_MODS_PATH, Env:\XSE_FO4_GAME_PATH -ErrorAction SilentlyContinue
$env:INSTALLDIR = Join-Path $PWD 'build\isolated-install'
xmake f -m releasedbg -y
xmake
```

The DLL is written to `build\windows\x64\releasedbg\`.
To build the Nsight Perf GPU counter profiler (NVIDIA only), download the login-gated Nsight Perf SDK
and pass `--nvperf_sdk=<folder holding include\nvperf_host.h>` to `xmake f`. Its DLL is delay-loaded
and installed to `F4SE\Plugins\FO4CommunityShaders\NvPerf`; leave the option unset for CI.
For clangd, generate a compile database with `pwsh scripts\gen-compile-commands.ps1`.

## Test

```powershell
xmake test -g unit --output-on-failure
xmake build -g shaders
xmake test -g shaders -j 1 --output-on-failure
```

Each shader suite has its own worker pool, so run one suite at a time with `-j 1`.
That also serializes compilation, so build first.

A process affinity mask limits the pool, so pin the shell to fewer cores for a background run.

Shader suites reuse compiled blobs from `.shader-test-cache`; entries are revalidated against source,
includes, and compiler on every hit. Set `FO4CS_SHADER_TEST_CACHE` to one folder to share it between
worktrees: sources that preprocess to the same text share one blob.

Add regression tests for critical behavior and real failure modes, not implementation
details. Validate rendering and hook changes in game before claiming they work.

The stock shader identity tables in `tests\data\` are generated; don't edit them by hand.

## Format

```powershell
pwsh scripts\format.ps1
```

Format only your changes with `-Path <files>` or `-Changed` (a full run takes ~30 minutes).
CI runs `scripts\format.ps1 -Check` on C++ and HLSL. Run
`git config blame.ignoreRevsFile .git-blame-ignore-revs` once to skip the bulk reformat in blame.

## Pull requests

- Work on a branch and open a pull request to `main`.
- The title is `type(scope): summary`, and the scope is optional. `.github\workflows\pr-lint.yaml`
  accepts `feat`, `fix`, `perf`, `refactor`, `build`, `ci`, `docs`, `chore`, `revert` and `test`.
- CI runs script syntax checks, `scripts\format.ps1 -Check`, the build, and the `unit` and
  `shaders` test groups.
- A user-visible change adds one line under `## [Unreleased]` in `CHANGELOG.md`.

## Changelog

`CHANGELOG.md` is the only maintained release history. It feeds the in-game
**General > Changelog** page and stable release notes. Keep versions newest first.
Each version is `## [X.Y.Z] - YYYY-MM-DD`, with its changes grouped under `### Added`,
`### Changed`, `### Fixed` and `### Removed`. `### For Mod Authors` holds changes for shader and
tool authors; it is in the release notes and stays out of the menu.

- One change per line, in short sentences that say what the player notices.
- The page shows the first sentence as the change and the rest as muted detail.
- A new feature leads with its name: `- **Wind**: Gusts sweep across the grass.`
- Setting names are bold. File, key and tool names are in backticks.

Builds embed the file directly in the DLL.

## Install or deploy

```powershell
xmake package FO4CommunityShaders
```

Packages are written to `build\packages\`.

To deploy, set one destination before running `xmake install`:

- `XSE_FO4_MODS_PATH` installs to
  `%XSE_FO4_MODS_PATH%\FO4CommunityShaders`.
- `XSE_FO4_GAME_PATH` installs to `%XSE_FO4_GAME_PATH%\Data`.

```powershell
xmake install
```

For development, `pwsh scripts\deploy-dev.ps1 -Mod <folder> [-Toml <file> | -Preset taa-all|dlss-all] [-NoRenderDoc] [-PathTracing] [-GlobalIllumination] [-WhatIf]` builds, mirrors the isolated install into an MO2 mod folder, overwrites its settings TOML with RemoteControl and CSEditor loaded and RenderDoc loaded unless `-NoRenderDoc`, raises the shader cache cap to 16 GiB unless the TOML sets `max_size_mb`, and verifies the DLL and PDB hashes. Path Tracing and Global Illumination each require their own switch. Switch on Advanced > Reload shaders on save first; `-ShadersOnly` then copies only changed shader files while the game runs, and the game reloads them.

Launch through MO2/F4SE. Enable only the features being tested in `Data\F4SE\Plugins\FO4CommunityShaders\FO4CommunityShaders.toml`, created on first launch.

## Nexus nightly

`.github\workflows\nexus-nightly.yml` uploads the newest dev prerelease to the Nexus nightly file
daily. It needs the `NEXUSMODS_API_KEY` secret and the `NEXUSMODS_FILE_ID` variable (the file's ID,
not a version's). Upload the first version by hand.
