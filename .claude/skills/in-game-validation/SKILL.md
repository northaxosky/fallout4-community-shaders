---
name: in-game-validation
description: Use before checking a render, hook or settings change in a running Fallout 4.
---

# In-game validation

A build proves that code compiles. A render or hook change needs a check in the running game.

## Deploy

```powershell
pwsh scripts\deploy-dev.ps1 -Mod <MO2 mod folder> -Toml <settings.toml>
```

- The script builds `releasedbg`, mirrors the install into the mod folder and overwrites its
  settings TOML. It then verifies the DLL and PDB hashes.
- The script refuses to run while the game is open, except with `-ShadersOnly`. Switch
  on `communityshaders.shadercache` `reloadOnSave` first; `-ShadersOnly` then copies only changed
  shader files, and the game reloads them.
- `-Preset taa-all` or `-Preset dlss-all` supplies a base TOML when `-Toml` is absent.
- `-WhatIf` lists the steps without building or copying.
- Remote Control and CS Editor always load. RenderDoc loads unless `-NoRenderDoc` is passed.
- Path Tracing and Global Illumination stay off unless `-PathTracing` or `-GlobalIllumination` is passed.
- Set every setting the test depends on in the TOML. The script copies it over the mod's TOML and
  loads every feature that has no `load` key.

## One launch

Every launch repeats game startup and the save load.

- Launch at once while the user plays another game. Only a performance measurement waits until no
  other game runs.
- List every check before launching, then run all of them in one launch.
- Change settings, poses, weather and debug views in the running game. Only a new DLL or a
  restart-only setting justifies a second launch. Feature activation needs a restart.
- Confirm the deployed DLL is the build under test before launching. The mod log prints its commit.
- Let shaders finish compiling before loading a save.
- Run `tgm` (god mode) and `tcai` (combat AI off) right after the save loads. A dead player ends
  the check and forces a reload.
- Both commands toggle. Read the console output to confirm the state.
- Freeze what the check does not need. `set timescale to 0` holds game time. `fw <weather id>`
  forces a weather, and the CS Editor weather lock keeps it.
- Use one stable save and scene, and record which.
- Wait on the event itself: save loaded, menu open, a frame count. A fixed sleep wastes the time
  after the event arrived.
- Size each timeout to the expected wait. A 10-minute timeout on a 20-second load hides a hang for
  10 minutes.
- Close the game when the last check finishes.

## DevBench

- `extern\bethesda-devbench` is the in-game control host. Its MCP tools load saves and run
  console commands. Console commands need `allowConsoleCommands` in its config.
- Remote Control adds tools through DevBench that toggle features and take RenderDoc captures.
- DevBench's Fallout 4 adapter supports AE 1.11.240 only.
- Prefer those tools for every game action. Fall back to screen clicking or OS input injection
  only when no DevBench tool covers the action.
- Control only a game this session launched. A game already running belongs to the user or to
  another session.

## Evidence

- A GPU-state claim needs a RenderDoc capture (`runtime-render-diagnostics` skill).
- `communityshaders.capture` screenshots are SDR even while the game runs in HDR. Pass `hdr: true`
  only to check highlights above paper white, which SDR clips.
- RenderDoc's API hooks add CPU cost and change timings. Pass `-NoRenderDoc` for every
  performance measurement.
