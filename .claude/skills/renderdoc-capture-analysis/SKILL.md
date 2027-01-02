---
name: renderdoc-capture-analysis
description: Use to inspect an existing Fallout 4 RenderDoc capture with the repository's headless analyzer.
---

# RenderDoc capture analysis

`scripts\rdoc-analyze.ps1` replays a capture in `qrenderdoc.exe` without its window and prints one
JSON result.

## Replay safety

- Run one replay at a time on the whole machine, across all sessions. Each can take several GiB
  of RAM and GPU memory.
- Before each replay, confirm that no `qrenderdoc.exe` or `renderdoccmd.exe` is running, also
  after a timeout. If one stays, stop; never close the user's processes.
- Gameplay can continue if enough RAM and GPU memory is free.

## Setup

- The script needs an installed RenderDoc. It looks in `-RenderDocPath`, then `RENDERDOC_PATH`,
  then `C:\Program Files\RenderDoc`.
- Captures come from `Documents\My Games\Fallout4\F4SE\FO4CommunityShaders\captures`.
- `<capture>` is a path or a substring of a capture name. It is the first positional argument, so
  a command given alone is read as a capture name.
- With no arguments the script runs `overview` on the newest capture.
- Name the capture explicitly when a finding must be reproducible.
- Images and dumps go to a new temp folder, printed as `Artifacts:`. `-OutputDir` changes it and
  must point outside the repository.
- `-TimeoutSeconds` defaults to 300 and accepts up to 3600. Raise it for a multi-frame or
  multi-GB capture.
- After a timeout, `progress.log` in the artifact folder names the last stage that started.
- Exit code 1 means the analyzer reported a failure, which includes a missing capture file.
- Exit code 2 means a setup error or a replay that ended without a result. Exit code 3 means a
  timeout.

## Start

```powershell
pwsh scripts\rdoc-analyze.ps1 -List
pwsh scripts\rdoc-analyze.ps1 <capture> overview
pwsh scripts\rdoc-analyze.ps1 <capture> triage
pwsh scripts\rdoc-analyze.ps1 <capture> passes
```

- `overview` maps marker regions, named resources by feature, and debug messages.
- `triage` ranks likely content, lifetime and resolution faults.
- `passes` lists each marker region with its actions and the resources it writes.

## Drill into the first anomaly

```powershell
pwsh scripts\rdoc-analyze.ps1 <capture> resource <name-or-id>
pwsh scripts\rdoc-analyze.ps1 <capture> stats <name-or-id> [--eid N] [--mip N] [--slice N]
pwsh scripts\rdoc-analyze.ps1 <capture> state <event-id>
pwsh scripts\rdoc-analyze.ps1 <capture> cbuffer <event-id> <stage> [--slot N] [--space N]
pwsh scripts\rdoc-analyze.ps1 <capture> disasm <event-id> <stage>
pwsh scripts\rdoc-analyze.ps1 <capture> dump <event-id-or-marker> [--outdir PATH]
pwsh scripts\rdoc-analyze.ps1 <capture> shaders [--table PATH] [--repeat N]
pwsh scripts\rdoc-analyze.ps1 <capture> swap <event-id> [capture|<shader-root>|<file.dxbc>] [--repeat N]
```

- `resource` gives a resource's description and its usage history.
- `stats` gives a texture's value statistics, at one event with `--eid`.
- `state` gives the pipeline state and bindings at one event.
- `cbuffer` decodes the constant buffer bound to a stage.
- `disasm` writes the disassembly of the shader bound to a stage.
- `dump` writes every texture bound at an event as an image, with a `manifest.json`.
- `shaders` ranks shaders by GPU time, with stock-table keys and source, in `shader-costs.tsv`.
- `swap` replaces an event's shader, compares output targets and times both variants.
- Use the names the application assigned to resources. Numeric IDs change between captures.
- Walk in presentation order. Stop at the first event where correct data becomes wrong.
- Read texture statistics and usage history. A successful API call and the shader source do not
  show what a resource holds.
- Decode the bound constant buffer before claiming a coordinate or scale bug.
- View the dumped images for crop, framing and position faults. Statistics do not show them.

## Ad-hoc probe

- Write a Python file that defines `run(session, actions, args, out_dir)`.
- Run it with `pwsh scripts\rdoc-analyze.ps1 <capture> script <file.py> [args...]`.
- Never launch `qrenderdoc --python` directly. The script starts it through ShellExecute and kills
  it at the timeout.
- A comment in the script records the reason: qrenderdoc starts an adb server that holds the
  caller's output pipe open.
- A probe argument that starts with a single dash, such as `-O`, is taken by PowerShell.

## Common proofs

- A clear followed by a read, with no producer write between them, shows that the pass never
  filled the resource.
- A compute SRV that aliases an active RTV or DSV shows the D3D11 OM/SRV binding hazard. Fix the
  dispatch scope and leave the shader alone.
- A texture with no views and no usage, which an earlier capture of the same process used as a
  copy source, is a RenderDoc phantom. The copy's record keeps it alive in the capture.
- For upscaling, compare render size, display size, viewport, target allocation and decoded
  provider constants. The final image alone does not show which one is wrong.

## Result

Finish with a concrete chain:

```text
pass A writes resource X at event N
pass B consumes X at event M
X is already wrong at N, or was never written before M
pass C presents the result
```

When the capture cannot show the first wrong transition, name the marker or named resource that
the next capture needs.
