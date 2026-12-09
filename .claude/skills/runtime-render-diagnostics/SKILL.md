---
name: runtime-render-diagnostics
description: Use for a rendering failure that shows only on the GPU in game, before changing render code.
---

# Runtime render diagnostics

This workflow covers black or stale output, bad framing, wrong upscaling, depth or motion faults
and binding hazards. A build proves none of them.

## Rules

- Reproduce and capture the failing state before changing render code.
- Start from the matching upstream pass. Find the first GPU event where correct data becomes wrong.
- Use the existing telemetry and markers first. Add temporary instrumentation only for a missing
  fact.
- A successful API call says nothing about a resource's contents. Read the contents in a capture.

## 1. Record the reproduction

- Record the commit and the deployed DLL SHA-256. `scripts\deploy-dev.ps1` prints both.
- Record the settings TOML, runtime, GPU, resolution, enabled features, upscaling method and
  quality, and the visible symptom.
- Use one stable save and scene (`in-game-validation` skill).
- Default to native TAA unless the bug involves upscaling. Under DLSS or FSR the scene renders
  into a reduced top-left region, so viewports and UVs differ.

## 2. Capture one run

- Captures need an installed RenderDoc. The feature finds `renderdoc.dll` through the registered
  installation, then `%ProgramFiles%\RenderDoc\renderdoc.dll`. `dll_path` overrides both.
- `scripts\deploy-dev.ps1` loads the RenderDoc feature unless `-NoRenderDoc` is passed. Give it
  the TOML that isolates the bug.
- Turn telemetry on in that TOML. Both presets in `scripts\dev-presets\` already do.

  ```toml
  [logging]
  telemetry = true
  ```

- Take the capture with F11, or with the `communityshaders.capture` tool that Remote Control
  registers in DevBench. A hotkey saved in DearModdingUI replaces F11.
- Captures land in `Documents\My Games\Fallout4\F4SE\FO4CommunityShaders\captures`.
  `capture_folder` overrides that.
- Keep `Capture Frame Count` at 1 unless the claim is temporal. It accepts 1 to 120, and the
  plugin requires 256 MiB of free disk for each captured frame.
- `capture_target` selects the device. `engine_d3d11` is the default. `temporal_d3d12` captures
  the D3D12 device that frame generation presents through.
- Take performance numbers from a run without RenderDoc. Its API hooks change the timings.
- Read the feature's `cs.telemetry` log lines for its ready, dispatch, rejection and failure
  fields. "Never called" and "called and rejected" have different causes.

## 3. Add temporary instrumentation only when a fact is missing

- Log one-shot structured records that carry frame and stage names.
- Add a matching `cs::render::annotation::ScopedEvent`, so the text log and the capture share
  boundaries.
- Record only the state that decides the suspected transition: resource identity and extent,
  viewport and scissor, bindings, feature settings, dispatch result and restoration state.

## 4. Analyze the frame

- Inspect the capture with the `renderdoc-capture-analysis` skill.
- Walk scene color, depth, motion, provider output, native post-processing, swapchain writes and
  `Present` in order.
- At each boundary compare the viewport, allocation, resource identities, decoded constants and
  actual draw geometry.
- Write the causal chain before editing, in the form that skill gives.

## 5. Fix and confirm

- Fix the first wrong transition. A later fix hides the symptom and leaves the wrong data in place.
- Remove every temporary hook, marker, log and config override.
- Run the suites `AGENTS.md` lists for the change. Then reproduce the original scene in game.
