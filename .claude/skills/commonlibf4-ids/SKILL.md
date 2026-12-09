---
name: commonlibf4-ids
description: Use when a hook, global, call site or layout needs an engine ID that CommonLibF4 lacks.
---

# Adding IDs to CommonLibF4

Community Shaders reaches the engine through `RE::ID::` entries. A missing entry goes into the
fork (`Dear-Modding-FO4/commonlibf4`) first. Community Shaders then moves its pin.

## Entry format

- Function and global IDs live in `include\RE\IDs.h`, inside `namespace RE::ID`.
- Vtables, RTTI and NiRTTI live in `IDs_VTABLE.h`, `IDs_RTTI.h` and `IDs_NiRTTI.h`.
- Each entry in `IDs.h` is `inline constexpr REL::VariantID Name{ OG, NG, AE };`.
- A missing trailing value repeats the last value given. `{ 838886 }` serves all three runtimes.
  `{ 0, 2318685 }` gives NG and AE the same ID.
- A runtime without the function gets `0` and a trailing comment:
  `ForwardAlphaImpl{ 338205, 0 };  // Inlined in NG/AE Forward`.
- Each class gets a namespace, and a nested class gets a nested namespace. Add to the existing
  block when the class already has one.
- Names are the engine names in PascalCase. A global takes no prefix (`Sun::PositionX`).
- A new entry sits beside the related entries in its class block.

## Evidence

- Each value needs evidence from its own binary: OG 1.10.163, NG 1.10.984, AE 1.11.240.
- An ID resolves at runtime through `Data\F4SE\Plugins\version-<ver>.bin` to one address per runtime.
- Resolve the IDs with an IDA or Ghidra MCP server, one database per runtime executable.
- Confirm that all three addresses start the same function. Matching callers, strings or byte
  patterns are valid proof.
- Give the user the evidence for all three runtimes before the push.
- The fork has no test for IDs, so a wrong value ships unchecked.

## Wrappers and layouts

- A wrapper calls the engine through `REL::Relocation`:

  ```cpp
  void Begin(std::uint32_t a_windowID)
  {
  	using func_t = decltype(&BSGraphics::Renderer::Begin);
  	static REL::Relocation<func_t> func{ ID::BSGraphics::Renderer::Begin };
  	return func(this, a_windowID);
  }
  ```

- A member whose offset differs per runtime uses
  `REL::RelocateMember<T>(this, REL::Offset{ OG, NG, AE })` from `include\RE\R\RelocateMember.h`.
- Runtime branching uses `REX::FModule::GetRuntimeIndex()`.
- A `static_assert(sizeof(T) == ...)` checks one layout only. `BSWaterShader` asserts the OG size
  `0x120` and returns `0x198` for NG and AE from `GetRuntimeSize`.

## Call sites inside a function

- `CallSiteAnchor` in `src\Render\EngineCallSite.h` names one call instruction inside a function:
  `{ name, function ID, { OG, NG, AE offsets }, target ID }`.
- `ResolveCallSite` checks at load that the instruction is a rel32 call to the target ID. It
  rejects any other instruction.
- A call to another target passes only when another mod's hook owns it. The hook then chains
  through that target, and the log carries a warning.
- Every runtime needs a real offset. The code reads offset `0` as the function's first
  instruction.

## Land

1. Branch from the fork's `main`. Commit as `feat(re): add the <thing> id`, or `fix(re): ...` for a
   correction.
2. Format with the fork's `.clang-format` (tabs). CI does not check formatting.
3. Push the commit to `main` of `Dear-Modding-FO4/commonlibf4`. It needs no pull request. CI
   builds `debug` and `releasedbg` with `msvc` and `clang-cl`, and runs
   `res\scripts\generate_headers.py --check`.
4. After the push, check out the pushed commit in `extern\CommonLibF4` and commit the pin here as
   `chore(deps): pin CommonLibF4 <sha8>`. The pin commit changes only `extern/CommonLibF4`.
5. Use the entry by name, for example `stl::detour_thunk<SetWeather_Hook>(RE::ID::Sky::SetWeather);`.
   `src\` and `features\` hold no `REL::VariantID{ <number> }` literal.
