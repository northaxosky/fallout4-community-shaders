<div align="center">

<h1>
  <picture>
    <source media="(prefers-color-scheme: light)" srcset="docs/branding/community-shaders-light.svg">
    <img src="docs/branding/community-shaders-dark.svg" alt="Fallout 4 Community Shaders" width="460">
  </picture>
</h1>

**Modern rendering features for Fallout 4, built as an open
[F4SE](https://f4se.silverlock.org/) plugin.**

Based on [Skyrim Community Shaders](https://github.com/community-shaders/skyrim-community-shaders).

<br>

[![CI](https://img.shields.io/github/actions/workflow/status/northaxosky/fallout4-community-shaders/pr.yml?branch=main&style=for-the-badge&label=CI&logo=githubactions&logoColor=white)](https://github.com/northaxosky/fallout4-community-shaders/actions/workflows/pr.yml)
[![Version](https://img.shields.io/github/v/release/northaxosky/fallout4-community-shaders?include_prereleases&sort=semver&display_name=tag&style=for-the-badge&label=version)](https://github.com/northaxosky/fallout4-community-shaders/releases)
[![License](https://img.shields.io/badge/license-GPL--3.0--or--later-blue?style=for-the-badge)](LICENSE)

[![Fallout 4](https://img.shields.io/badge/Fallout%204-OG%20%7C%20NG%20%7C%20AE-3a7d44?style=for-the-badge)](https://www.nexusmods.com/fallout4)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?style=for-the-badge&logo=cplusplus&logoColor=white)](xmake.lua)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D6?style=for-the-badge&logo=windows&logoColor=white)](#-building-from-source)

<sub>[Install](#installation) · [Features](#features) · [Activation](#feature-activation) · [Shaders](#shader-compilation) · [In-game Menu](#in-game-menu) · [Building](#building-from-source) · [Compatibility](#compatibility-notes) · [License](#license)</sub>

</div>

> [!WARNING]
> **Beta.** Features are still being developed and tested.

---

## Requirements

| | |
|---|---|
| **Game** | Fallout 4 **1.11.240** (AE), **1.10.984** (NG) or **1.10.163** (OG). |
| **[Fallout 4 Script Extender (F4SE)](https://f4se.silverlock.org/)** | Required. |
| **[Address Library for F4SE](https://www.nexusmods.com/fallout4/mods/47327)** | Required. |
| **[Addictol](https://www.nexusmods.com/fallout4/mods/84214)** | Recommended. All-in-one engine patch (stability, performance, bug fixes) by Dear-Modding-FO4 (includes me), the maintainers of the CommonLibF4 fork this plugin builds on. |
| **[DearModdingUI](https://github.com/Dear-Modding-FO4/DearModdingUI)** | Recommended. Provides the in-game menu, performance overlay, and shader compilation window. Use DearModdingUI 0.3.1 (host ABI 3.1) or a later 0.3.x release; 0.3.0 connects but cannot open the CS Editor window from the menu, and hosts of another ABI major are logged and ignored, leaving Community Shaders headless. |

---

## Installation

Download a package from [Releases](https://github.com/northaxosky/fallout4-community-shaders/releases) and install it with your mod manager. The **Latest** release is stable; the prerelease is the newest development build. Uninstall by removing the mod.

See the [changelog](CHANGELOG.md) for release history, also available in-game under **General > Changelog**.

Report problems through [Issues](https://github.com/northaxosky/fallout4-community-shaders/issues/new/choose) with `Documents\My Games\Fallout4\F4SE\FO4CommunityShaders.log` attached. For questions, join the [Community Shaders Discord](https://discord.com/invite/nkrQybAsyy) and use its [Fallout 4 channel](https://discord.com/channels/1080142797870485606/1553853859972124712).

---

## Features

> Shader Fixes is always on. Every other feature ships **inactive**, and not all are fully validated. See
> [activation](#feature-activation).

| Feature | Purpose |
|---|---|
| **Screen Space Shadows** | Contact shadows and finer shadow detail. |
| **Terrain Shadows** | Long-range shadows from terrain. |
| **Sky Sync** | Sun, moon and godray lighting follow the bodies in the sky, with an optional alternate sun path. |
| **Cloud Shadows** | Shadows from clouds that move across the landscape and water. |
| **Volumetric Shadows** | Blurred sun shadow maps that soften the sun's soft, rim, and back lighting and shadow the sun on water and effects. |
| **Terrain Variation** | Stochastic terrain texture sampling to reduce tiling, including LOD terrain and landscape-textured meshes. |
| **Terrain Blending** | Terrain blends into objects that sink into it, removing the hard seam. |
| **Better Grass** | Grass past the loaded cells, no grass inside objects, and GPU culling and thinning of grass. |
| **Grass Collision** | Grass bends under the player and nearby actors. |
| **Grass Lighting** | Grass darkens toward its roots, and each patch takes light as a rounded clump. |
| **Extended Materials** | Parallax on objects and terrain, with sun parallax shadows; object parallax needs a height map in the specular texture's alpha. |
| **LOD Blending** | LOD terrain and object brightness and gamma matching, optional terrain vertex-color removal. |
| **Screen Space GI** | Ambient occlusion and indirect lighting. |
| **Path Tracing** | Hardware path tracing with optional DLSS Ray Reconstruction. Requires a DXR 1.1 GPU and the [Fallout 4 build of Creation Engine Raytracing 0.1](https://github.com/Gistix/CreationEngineRaytracing/releases). |
| **Global Illumination** | Raytraced ambient light and reflections over the regular scene. Requires a DXR 1.1 GPU and the [Fallout 4 build of Creation Engine Raytracing 0.1](https://github.com/Gistix/CreationEngineRaytracing/releases). |
| **Subsurface Scattering** | Separable or Burley scattering for skin, replacing the vanilla skin blur. |
| **Skylighting** | Scales ambient light and reflections by how much sky a surface can see. |
| **Light Limit Fix** | Smoke, fire, glow, rain and water receive every nearby light, with portal-strict lights bound to rooms and a clustered light count debug view; physically based inverse-square falloff for lights authored in [light TOML files](features/LightLimitFix/README.md), with converting unauthored lights opt-in. |
| **Vanilla PBR** | GGX highlights for vanilla materials; with Dynamic Cubemaps, reflective surfaces reflect the live world. |
| **TruePBR** | Physically based materials from [PBR material files](docs/authoring/pbr/README.md) for meshes, landscape, decals, grass and hair, with a live material editor. |
| **Dynamic Cubemaps** | Water reflections that respond to the surrounding scene, and the live environment for Vanilla PBR and Image Based Lighting. |
| **Image Based Lighting** | Ambient light and fog tint from environment and sky cubemaps; requires Dynamic Cubemaps. |
| **Water Effects** | Water parallax and sunlight caustics on submerged surfaces. |
| **Real Rain** | Rain as refractive drops, sized for the weather's rain, that catch the sun and nearby lamps. |
| **Unified Water** | Distant water matches near water; placed water keeps vanilla distance rendering. |
| **Shader Fixes** | Fixes for bugs in vanilla shaders and motion data, such as black pixels in ambient lighting. |
| **Upscaling** | TAA, FSR 3/4, and DLSS. |
| **Frame Generation** | FSR 3/4, DLSS, and supported Multi Frame Generation modes. |
| **HDR Display** | HDR10 output with configurable paper white and peak brightness; needs borderless windowed mode and Windows HDR on at launch. |
| **Screenshot** | PNG and HDR PNG captures with optional aspect-ratio crops, interface-free capture and copy to clipboard. |
| **Performance Overlay** | FPS, frame-time, and latency graphs, plus per-feature GPU timings. |
| **CS Editor** | Weather picker, weather lock, time controls, a light editor, edits of weathers and interior lighting that [presets](docs/authoring/presets.md) can ship, and feature overrides by weather, time of day and place. |
| **RenderDoc** | In-game frame capture for debugging. |
| **Remote Control** | Drives Community Shaders from AI assistants and scripts through the [DevBench](https://github.com/northaxosky/bethesda-devbench) plugin. |

---

## Feature activation

Shader Fixes is always on and has no switch. Every other feature starts inactive and is opt-in. Settings live in `Data\F4SE\Plugins\FO4CommunityShaders\FO4CommunityShaders.toml`, created on first launch (in MO2, under Overwrite) and kept across updates. Uncomment a line to change it, or use the in-game menu:

```toml
[features.ScreenSpaceShadows]
load = true
```

Feature loading is evaluated **at startup**—restart the game after enabling or disabling features. Settings for already-loaded features can be adjusted live in-game.

The menu writes only changed values. Reset restores each setting's commented default.

---

## Shader compilation

Shaders compile at startup when they are not already cached, such as on first launch or after an update that changes them. When compilation takes over a second, Continue, Load, and New Game wait behind the main menu's loading spinner until it finishes, and DearModdingUI shows a progress window.

Press Esc on the main menu to play during compilation instead, for that launch only. Shaders not yet compiled render as stock, and compilation slows down to leave the game CPU time. To never wait, turn on Advanced > Shader Cache > Play while shaders compile, which applies at the next launch. Loads that bypass the main menu, such as the console `load` command or autoload mods, are never held and render stock shaders until compilation finishes.

---

## In-game Menu

Settings, feature toggles, and the performance overlay use [DearModdingUI](https://github.com/Dear-Modding-FO4/dearmoddingui). Without it, edit the TOML file instead.

---

## Building from source

See [CONTRIBUTING.md](CONTRIBUTING.md) for setup, building, testing, and deployment.

---

## Compatibility notes

- ENB and the standalone Cloud Shadows (Asciim0v) and Motion Vector Fixes mods are unsupported.
- Conflicting mods turn off the CS features they overlap; Home > Compatibility lists them.
- Native HDR mods (RenoDX, Special K HDR) are unsupported with Upscaling or Frame Generation and untested otherwise.
- Linux/Proton needs a Windows 10 `d3dcompiler_47.dll` in the prefix's `system32` or next to `Fallout4.exe`; Proton's built-in compiler cannot build the shaders.
- Upscaling requires a DX12-capable GPU. DLSS requires compatible NVIDIA RTX hardware.
- For Ray Reconstruction, select DLSS in Upscaling and **DLSS Ray Reconstruction** as the Path Tracing or Global Illumination denoiser. If unavailable, they use NRD Reblur.
- Global Illumination keeps native lighting on first-person hands and weapons. Screen Space GI pauses on frames with traced indirect light. When both raytracing features load, Path Tracing owns **Use Ray Query** and **Validation Layer** even when switched off, and takes precedence when switched on.
- FSR 4 requires compatible AMD Radeon hardware.
- Upscaling (except TAA), frame generation and HDR output require windowed or borderless mode, not exclusive fullscreen (`bFull Screen=1`).
- ReShade (standard `dxgi.dll` install) works with Upscaling and Frame Generation: effects apply before the UI, appear in generated frames, and get non-reversed depth (`RESHADE_DEPTH_INPUT_IS_REVERSED=0`).
- Upscaling methods can change while playing, and switching may briefly pause rendering; frame generation on/off and its method need a restart.
- Terrain Shadows ships heightmaps for the base-game and DLC worldspaces; other worldspaces need an xLODGen height map export.
- RenderDoc capture requires an installed RenderDoc, found automatically; `dll_path` overrides it.
- Remote Control registers its tools only when the DevBench plugin is installed; it runs no server of its own.

---

## License

Licensed under **GPL-3.0-or-later** with the project [Modding and Linking Exceptions](EXCEPTIONS.md). See [LICENSE](LICENSE) for the full text.
