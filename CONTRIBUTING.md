# Contributing

Keep changes focused and preserve existing behavior. Rendering changes need in-game
validation as well as a successful build.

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

Fetch in `extern\community-shaders-shared`, merge the desired upstream tag/SHA into its
`main`, and push that shared repository. Bump the FO4 CS submodule pin and validate the
DLL build, all tests, formatting, and package. Review changes to consumed manifest paths with
`git -C extern\community-shaders-shared log <old>..<new> -- <paths>`.
FO4 never replaces an upstream shader path: consume unchanged files through `xmake\shared.lua`;
host translations belong under `Shaders\FO4\` or in a minimal shared seam commit.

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
xmake test --output-on-failure
```

Shader suites reuse compiled blobs from `.shader-test-cache` (override with
`FO4CS_SHADER_TEST_CACHE`); entries are revalidated against source, includes, and compiler on every hit.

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

## Changelog

`CHANGELOG.md` is the only maintained release history. It feeds the in-game
**General > Changelog** page and stable release notes. Keep versions newest first.
The in-game parser reads only `## MAJOR.MINOR.PATCH` headings, single-line `- `
bullets, and `### Highlights` / `### Changes` (bullets before either belong to
Changes); everything else is ignored. A release that leads with 3-5 highlight
bullets puts them under `### Highlights`; Home shows the newest such release.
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

For development, `pwsh scripts\deploy-dev.ps1 [-Mod <folder>] [-Toml <file> | -Preset taa-all|dlss-all] [-NoRenderDoc] [-WhatIf]` builds, mirrors the isolated install into an MO2 mod folder, overwrites its settings TOML with the dev tools (RenderDoc, RemoteControl, CSEditor) always loaded, and verifies the DLL and PDB hashes.

Launch through MO2/F4SE. Enable only the features being tested in `Data\F4SE\Plugins\FO4CommunityShaders\FO4CommunityShaders.toml`, created on first launch.
