# AGENTS.md

Windows C++ F4SE plugin for modern Fallout 4 rendering, built with `/std:c++latest`. The build
output is `FO4CommunityShaders.dll`.
`README.md` covers activation and compatibility. `CONTRIBUTING.md` covers setup, build, test,
format, deploy and pull requests.

## Layout

- [Skyrim Community Shaders][upstream] is the specification for every upstream-backed feature. The
  `extern\community-shaders-shared` submodule commit pins the upstream revision.
- `docs\FEATURES.md` classifies features as port, extension, mixed, N/A or superseded and maps the
  unfinished ones. `docs\deviations\` records each FO4 difference in output, behavior or coverage.
- `docs\authoring\` holds the guides for mod authors.
- `src\` owns lifecycle, render hooks, settings and host UI. `features\<Name>\` attaches its sources
  to the single DLL.
- `package\` mirrors `Data\`. Reconstructed engine HLSL lives in `package\Shaders\`. Feature HLSL
  lives in `features\<Name>\Shaders\`.
- HLSL compiles at runtime from those sources. Each build deletes `build\ShaderStage\Shaders\` and
  restages it from them and from the shared files in `xmake\shared.lua`.
- The UI forwards to DearModdingUI through CommonLibF4. The plugin has no local ImGui menu and no
  fallback menu. See `src\Host\README.md`.
- Search with rg or Grep from the repo root. Exclude `extern\` and nested worktrees.

## Rules

- Feature work follows the `feature-development` skill. It covers parity, translation comments,
  lifecycle contracts, settings and shader ownership.
- Fix an upstream or shared-code bug at its source and open an upstream pull request
  (`upstream-contribution` skill). A note or an FO4-only patch leaves the bug in upstream.
- A fix for a vanilla game bug goes in the always-on Shader Fixes. A fix for a bug in our feature
  goes in that feature.
- Every change deletes the code it replaces. Leave no parallel path, dead helper, shim or stale
  comment.
- Reach the engine through typed CommonLibF4 (`RE::ID::`, wrappers) and `src\Render\Engine.h`.
  A raw ID or offset can differ between OG, NG and AE.
- Engine addresses, IDs, offsets and layouts need evidence for each runtime. Valid evidence is
  CommonLibF4, a disassembly finding or a RenderDoc capture.
- The supported runtimes are OG 1.10.163, NG 1.10.984 and AE 1.11.240. Keep every OG/NG/AE
  `REL::VariantID` address and runtime guard.
- World-position reconstruction follows the `engine-camera-transforms` skill.
- ENB is unsupported. Its rule in `src\Compat\Rules.cpp` deactivates every feature.
- A render or hook change needs an in-game check (`in-game-validation` skill). The pull request
  states what ran in game and what did not.
- A commit that raises `plugin_version` in `xmake.lua` publishes a stable release from CI. A
  contribution never changes it.
- Fix a skill or document in the change that finds it wrong, stale or missing a step. The next
  session loads the same file and repeats the mistake.

## Build and test

```powershell
xmake f -m releasedbg -y             # once per checkout or worktree
xmake -y FO4CommunityShaders         # -> build\windows\x64\releasedbg\
xmake test -g unit --output-on-failure
xmake build -g shaders               # parallel C++ build before serial shader suites
xmake test -g shaders -j 1 --output-on-failure
```

- A git worktree nested under the checkout (for example `.claude\worktrees\`) needs `-P .` on
  every xmake command. Without it xmake loads the outermost `xmake.lua` and builds the parent
  checkout.
- Warnings are errors (`/W4 /WX`).
- Format only touched files with `pwsh scripts\format.ps1 -Path <files>` or `-Changed`. A full run
  takes about 30 minutes.
- Only run tests that use the files you touched. `xmake.lua` and the includes in `tests\` show
  which. Most C++ has none, so building the plugin is enough. CI runs everything.

  | Change | Suites |
  |---|---|
  | Injected shader | `StockShaderIdentityTests/FeatureShaderCompileAE`, `StockShaderIdentityTests/FeatureShaderIsolatedAE`, `StockShaderIdentityTests/FeatureShaderCompileOG` |
  | Runtime-compiled shader | `RuntimeShaderTests/RuntimeShaderCompile` |
  | Shader recipe, cache or stock-table C++ | Shader build and test commands above |

- For one suite, use `xmake test --output-on-failure FeatureConfigTests/FeatureConfig`.
  Suite names must match exactly. A wrong name runs zero tests and reports a pass.
- Always pass `--output-on-failure`. Without it xmake discards the failure output.

[upstream]: https://github.com/community-shaders/skyrim-community-shaders
