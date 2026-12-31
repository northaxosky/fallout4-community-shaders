# DearModdingUI forwarding client

Community Shaders has no standalone UI renderer. It consumes the official header-only
DearModdingUI client API published by the pinned CommonLibF4 submodule and uses forwarding calls
only. It does not compile or link Dear ImGui, share an ImGui context, install a menu `Present` or
window-procedure hook, or enumerate host modules itself.

## Lifecycle

The menu-owned TOML state is parsed during core plugin startup, independently of host discovery.
Persisted debug-view selections are applied after shader-injection validation when D3D11 becomes
ready. At F4SE `kPostPostLoad`, after feature registration is complete, `HostClient` calls the
official `dmui::Client::Connect`. The client accepts any ABI 2.x host. Calls a host does not
support are skipped and that UI is not shown. Other major versions are rejected before registering anything. No
compatibility shim is provided for superseded development snapshots. It then registers all category
descriptors before any page that references their stable IDs:

- Home, Advanced, Profiling, Presets, and Changelog pages under the General category; Profiling
  shows pass timings, then the Performance Overlay feature page (`Feature::IsInFeatureList`);
- one settings page for every menu-visible registered feature that is in the feature list,
  including inactive features under Unloaded;
- the managed Shader Compilation Overlay and feature status pages, and one page with a hotkey for each
  `Feature::GetWindow()` (`FeatureWindow.h`): the Performance Overlay and the CS Editor window;
- the Undo, Redo and Clear Shader Cache actions;
- frame and page-activity observers;
- each `Feature::GetHotkeys()` entry, such as the Weather Window toggle;
- the custom shaders toggle and contextual Performance Overlay, RenderDoc, and log-dump hotkeys;
- the undo and redo hotkeys, enabled only while a Community Shaders page is open;
- the block previous and block next shader hotkeys, enabled only while Advanced > Shader Blocking is
  on.

The host-ready state remains authoritative for render services. The final D3D11-facing swapchain
is attached from `D3D11Bootstrap` after any upscaling proxy has replaced the native chain. A busy
or not-yet-ready renderer is retried from the host frame observer. Community Shaders never creates
a fallback menu if discovery, registration, readiness, or swapchain attachment fails.

With no compatible host, shader features, presets, TOML configuration, telemetry, and fullscreen
debug selections continue headless. There is intentionally no menu, overlay, notification UI, or
diagnostic hotkey path.

Frame annotations (`diagnostics.frame_annotations`, Advanced > Diagnostics) install hooks only when on at
startup; the checkbox toggles per-draw events live. RenderDoc captures force them on.

Startup loading is edited only in Advanced with positive checked-to-load controls. Home reports
startup results; feature pages retain live effect controls and actionable failure/restart notices.
General sorts first, live feature categories follow the established feature-category order, then
Other, and deterministic custom categories, with Unloaded after live features and Overlay
last. Distinct custom labels receive distinct stable IDs even when ASCII normalization collides.
Only categories referenced by pages are registered. The client explicitly requests `cloud-sun`,
and Lighting requests `sun-horizon` without changing its label or ID. Other categories retain
host-inferred defaults, including the gear icon for General.

Folder actions pass the absolute UTF-8 path of the configuration, log or cache identity file to
`Client::OpenExternal` with `DMUI_EXTERNAL_TARGET_VIRTUAL_FILE_PARENT`. The host resolves that
existing file's physical backing location through MO2/USVFS before opening its containing folder;
Community Shaders neither resolves the backing path nor launches Explorer itself. Configuration
actions use `FO4CommunityShaders.toml`, created on first launch. Cache actions use the
existing cache identity file and do not guess a future Overwrite destination.

The host supports readable, nonempty loose files. Empty files, directories, archive interiors,
and unsupported backing namespaces fail explicitly, without opening a guessed or unresolved
location. Resolution and launch failures surface the DmUI result in a notification and log the
native Windows error. The service does not promise an unvirtualized child process.

## Native services

The integration uses host-native frame demand, contextual hotkeys, settings tables and rows,
settings reset treatment, search, theme status colors, notifications, dialogs, imported D3D11
images, annotated plots, video-memory queries, managed overlay placement, links, FAQ rows, status,
and diagnostics. Texture previews import the feature's same-device single-sample SRV and cache the
owner-scoped handle until the provider changes, the renderer generation changes, the host
invalidates it, or the page deactivates. Transient host/backend failures retry at a bounded cadence;
unsupported resources remain suppressed until their source or renderer generation changes.

Project and feature download links use the host's native external-open service with URI targets, so
successful clicks open the default browser. Host dispatch or launch failures follow the existing
link-row failure logging path; there is no shell or clipboard fallback. Disabled placeholders remain
non-actionable.

Every feature page opens with the framework `Enabled` checkbox (committed through `FeatureManager::CommitLiveSettings`,
saved as `enabled` beside `load`) unless the feature opts out through `SupportsEnableToggle()`.

Feature pages group controls with `cs::ui::Section` (`Menu\Section.h`): a host panel titled by the
native section header. `ui::Collapsible` swaps in the host's collapsing header; the host keeps no
expanded state, so the section remembers it per session and the host shows the item count.
Every control on a feature page is a host field row (`Menu\SettingField.h`, `Menu\SettingWidgets.h`):
a label beside the control, a description from the schema `.Help()` text, a per-row Reset enabled
while the value differs from its default, and a "Restart required" warning for settings in
`Feature::RestartPending()`. Fields cannot nest in a host settings row, so pages are
`Section`s of standalone fields. `SettingsEdit::Bind(_live)` draws schema members from the feature's
draft; widgets never write live state. After the page draws, `FeatureManager::CommitEdits` posts the
changed keys as one commit at the frame boundary (text fields commit when the edit completes), and
leaving the page flushes the keys still unsaved. Each saved commit is one step of
`FeatureManager::History()`, whose undo puts the feature's whole stored table back;
`ui::EditSetting`, `ui::EditChoice` and `ui::DrawField` cover values outside a schema, and
`ui::EditSession` (`Menu\EditSession.h`) shows their edits live and saves each once, when its control
is released or no longer drawn. The page ends with a "Restore defaults" field, enabled while
`Feature::HasModifiedSettings()` reports a difference from the defaults or, where an enabled preset
sets a value, from the preset. Notifications carry a title (feature or preset name, else Community
Shaders).

A feature with a `GetEditorTitle()` also gets a page inside the CS Editor page, picked from a
dropdown. `DrawFeatureEditor` runs its `DrawEditor()` with that feature's own draft, A/B lock and
quarantine, so a failure there leaves the CS Editor running. The page saves through the CS Editor's
`ui::EditSession`. The CS Editor window draws the same page as a focused overlay. A window with
`FeatureWindow::wantsInput` gets the mouse and keyboard while that returns true, hides while the
menu is open, and closes on Escape.

The Performance Overlay frame graphs are host annotated plots with 30/60/120 FPS reference lines
in theme colors.

The Shader Compilation Overlay shows once a batch has compiled for over a second, then a brief
"Shaders ready" summary, so a warm cache never flashes it. While
`shader_cache.background_compilation` is off, the engine-native `Main::GetCanLoad` hook keeps the
main menu's Continue, Load, and New Game queued behind its own spinner. Escape, read through
`MenuControls` only during that wait, releases them for the session; loads that bypass the menu
(console `load`, autoload mods) proceed with stock shaders. Quitting stops pending compiles. The
window is centered with the ABI 2.2 `SCREEN_POSITION` anchor; older hosts do not show it.

Performance Overlay's offset is an author default, and its size follows the drawn content.
DearModdingUI persists the user's arrangement in its `imgui.ini`; Reset Layout discards it and
reapplies the defaults.
The host applies content scaling exactly once.
Overlay sampling runs from the frame observer rather than depending on a visible settings page.
`render::FrameBoundary` (the `Main::OnIdle -> Main::Swap` call) owns the `render::FrameDispatcher`
drain and RenderDoc capture progression, so Remote Control and capture work without the host. Posted
work runs on the thread that edits feature settings.

`dmui::DialogSession` owns confirmation and text-entry dialogs and polls from the render-thread
frame observer. Preset identity and name and the capture directory are captured when opening
the relevant dialog. Rejected submissions retain the text and show validation or filesystem
errors in the host dialog. Notifications post directly to the any-thread host service;
without a connected host, they are logged instead.

Performance Overlay, CS Editor window and Weather Window hotkeys are registered disabled unless their
owning feature is healthy and enabled.
RenderDoc capture hotkeys additionally require a loaded capture API. IDs use the
`dearmodding.cs.*` namespace, and host overrides remain authoritative after registration.
A rejected configured chord registers its hotkey unbound; a failed hotkey never disables the menu.
