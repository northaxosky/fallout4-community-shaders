# Changelog

All notable changes to Fallout 4 Community Shaders are listed here, newest first.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added
- **TruePBR**: Meshes, landscape, decals, grass, hair and item previews can use physically based materials from PBR BGSM files. They support parallax, clear coat, fuzz, subsurface, foliage and glints, recolor through vanilla palettes and color swaps, and the menu edits them live and saves them.
- **Path Tracing**: Hardware path tracing through Creation Engine Raytracing, with optional DLSS Ray Reconstruction.
- **Wetness Effects**: Rain wets surfaces and gathers in puddles, and covered spots stay dry. Walls carry running water, shores stay wet, puddles reflect the scene, and drops draw rings on rivers, lakes and the sea. Hair shines in the rain, and **Skin Wetness** sets how much.
- **Real Rain**: Rain falls as drops that catch the sun and nearby lamps and lean with the wind. **Enable Gusts**, **Enable Shells** and **Rain Curtains** add gust sheets, haze and distant storm curtains.
- **Wind**: Storm wind wanders, turns and lulls, and gusts sweep across the grass. Grass, nearby trees and cables turn with it.
- **Advanced Skin**: Skin gets a broad and a tight highlight, soft fuzz at the edges and pores. With Wetness Effects, rain leaves a film of water on it, faces included.
- Characters sweat when their action points run low, and stay wet up to the water line after a swim. This is part of Advanced Skin and needs Wetness Effects.
- **Hair Specular**: Hair gets highlights that follow the strands, light passing through it and its own shadows.
- **Better Grass**: Grass grows 8 cells out, or up to 16 with **Far Grass Radius**, and stays out of rocks, roads, floors and walls. Distant clumps use the grass mod's LOD models from `meshes\LOD\Grass`, or simpler versions of its own meshes.
- **Grass Lighting**: Grass darkens toward its roots, and each patch is lit as a rounded clump. **Brightness** darkens vanilla grass that looks too bright.
- **Grass Collision**: Grass bends under the player and nearby actors and eases back after they pass.
- **Shader Fixes**: Fixes bugs in the game's own shaders and motion data. It is always on.
- **Scene Overrides**: The CS Editor can change feature settings by time of day, in interiors and by place. Your own settings return when you leave.
- **CS Editor window**: **CS Editor Window** on its page, or Ctrl+F10, opens the editor over the running game, with a free camera, a walk mode and light markers you can click. The weather holds while it is open, and closing it returns to the menu if you came from there. Opening the menu closes the editor.
- **CS Editor Lights page**: Edits loaded lights live, one at a time or every light of a form. It needs Light Limit Fix and saves to `Lights\CSEditor.toml`.
- **CS Editor Skin page**: Changes a skin texture on everyone, all skin of one person, or one texture on one person, while you look at them. It needs Advanced Skin and writes the material and character files.
- **CS Editor Records page**: Edits weathers, interior lighting and precipitation. Presets can include the edits.
- Weather overrides also cover Cloud Shadows, Screen Space GI, Screen Space Shadows, Skylighting, Subsurface Scattering, Wetness Effects and Real Rain.
- Several presets can be on at once, in an order you pick. Your own changes always win over them.
- Presets can be exported with the features you pick, an author, a version, a description and pictures. The Presets page can be searched and filtered by tag.
- Undo and Redo step through setting changes on every feature page. Ctrl+Z, and Ctrl+Y or Ctrl+Shift+Z, do the same.
- Lamps, candles and fires cast small contact shadows. This is part of Screen Space Shadows and needs Light Limit Fix.
- **Match refresh rate** in Frame Generation caps real frames so that generated output matches the display. It is on by default, applies with VSync off and never goes below 60 FPS.
- **Interpolate UI** in Frame Generation makes the interface move at the output frame rate.
- **Glass** in Vanilla PBR makes windows, beakers, car glass and other see-through glass reflect the world around them by viewing angle, catch the sun and lamps, and stay clear. Glass the game draws solid, such as most liquor bottles, does not change.
- **Metal Tint** in Vanilla PBR colors metal highlights and live reflections with the metal's own texture. 0 restores the old look.
- **Override Sky North** in Sky Sync turns the sky, the sun's path and its shadows to a heading you choose.
- **Reflection Cubemap Distance Fallback** in Image Based Lighting fades distant ambient light and fog to the sky's. It works only in the Luminance Ratio and Color Ratio DALC modes.
- Image Based Lighting's weather profiles can also set **DALC Mode**, both distance fallback options and **Preserve Fog Luminance**.
- The Performance Overlay has five styles, a target FPS, value colors and stutter highlights.
- Each feature page shows the GPU time its passes take per frame.
- Home and the log list shader files that are missing or differ from this release, for example after another mod overwrote them.
- Numpad * switches all custom shaders off and on, to compare with the stock look. The choice lasts until you quit.
- Esc on the main menu unlocks Continue, Load and New Game while shaders still compile. It applies to that launch only.
- Advanced sets whether you can play while shaders compile and how large the shader cache can get. It also opens the log folder for bug reports.
- The menu warns when DLSS is selected above 8192 pixels on either side, and when the display runs below 120 Hz with Frame Generation.
- HDR Display shows the peak brightness your display reports.
- The screenshot key can be changed in the menu's Settings, under Client hotkeys.
- Home lists the enabled presets.
- A click on a feature on Home opens its page.
- **Preset folder** on the Presets page opens the folder of the selected preset.
- Advanced shows the game version and the swap chain, for bug reports.
- Upscaling shows the render scale of each quality preset.
- Upscaling says why NVIDIA Reflex or Anti-Lag 2 is not running.
- Screen Space GI lists what each preset runs.
- Light Limit Fix shows how much video memory **Shadow Cache Slots** takes.
- A failed water cache build shows a message on screen.
- Checking **Wumbo** on Home throws a party.

### Changed
- The menu needs DearModdingUI 0.3.1 or newer. With 0.2.x, Community Shaders runs without a menu.
- The menu remembers which sections you left open.
- Home names the features waiting for a restart.
- Settings that do nothing while their switch is off are grayed out on more pages.
- **Regenerate** in Unified Water shows that the rebuild is scheduled for the next launch.
- A feature's page names the scene overrides that replace its settings right now.
- A message about failed shaders stays on screen until you hide it on Home.
- **Take Screenshot Now** leaves out the menu and the HUD.
- The menu's search finds each feature's settings, not only its page.
- Colors in Subsurface Scattering, True PBR and Path Tracing use a color picker.
- Exclusive fullscreen runs with TAA, without frame generation or HDR output. It used to show as a fullscreen-sized window.
- Smoke, steam and fog take the scene's sun and ambient light, and darken in dim light. This needs Image Based Lighting, Skylighting or a shadow feature.
- **Min F0** in Vanilla PBR defaults to 0. A saved value stays.
- Shaders compile faster while the main menu waits, on nearly all CPU threads instead of half. Shaders with the same code compile once, and the first launch after this update rebuilds the cache.
- Places with 40 or more visible lights render their lighting about 20% faster, with the same picture.
- Surfaces in full sun shadow and terrain away from objects cost less GPU time.
- The changelog sorts each release into Added, Changed, Fixed and Removed.
- **What's new** on Home names the newest features.
- Turning Screen Space GI off frees about 464 MiB of video memory at 4K. Skylighting frees about 120 MiB after a second in any interior.
- Weather changes ease in and out while the CS Editor is loaded. **Weather Transition Length** makes them up to 10 times shorter or longer.
- Weathers picked in the CS Editor switch at once by default. Turn off **Accelerate Weather Change** for a slow fade.
- Colors in the CS Editor open a color picker with favorites and recent colors.
- The Performance Overlay stays on after a restart, and the menu can switch it.
- Water reflections bend half as much with the waves with Dynamic Cubemaps on, so they hold together better near the shore.
- The sun and its glare brighten toward the display's peak brightness in HDR.
- HDR menus and overlays blend the same way as in SDR.
- Object parallax keeps thin details, and parallax shadows have softer edges. Landscape height blending fades out with distance.
- Bounce light from Screen Space GI is more even, shows less noise when you turn and has the right color strength.
- The brightness of the experimental HQ specular in Screen Space GI changed. It no longer applies the surface's reflectance twice.
- Walls, rocks, curbs, mounds, leaf piles and placed plants take on the ground's material where they touch it. This replaces the old fade of the ground over them.
- Motion Vector Fixes is now part of Shader Fixes, so it is always on and has no switch. Remove the standalone Motion Vector Fixes mod: all features stay off while it is installed.

### Fixed
- **Cloud Shadows**: Moving the camera no longer makes nearby surfaces suddenly brighten or darken.
- **Terrain Shadows**: Shadows on distant mountains no longer flicker as the camera moves.
- The game's own FXAA no longer blurs the picture with Upscaling on.
- The game's own TAA stays on when Upscaling is off at startup. Hair, wet surfaces, grass and the sky no longer show a fixed noise pattern with it.
- The view through reflex sights and other clear weapon glass no longer doubles while you turn with Frame Generation.
- Frames no longer wait for the display with VSync off, so variable refresh rate works in borderless mode without High FPS Physics Fix.
- **Frame Rate Limit** works on every graphics card. It did nothing on NVIDIA cards with FSR frame generation.
- DLSS and FSR fill the screen at the waterline. The view above the water used to shrink into the top left corner.
- Frame Generation says why DLSS is unavailable, for example that GPU scheduling is off in Windows, and what to do about it.
- DLSS and FSR show as unavailable when their D3D12 device cannot start, and TAA runs instead. The menu shows the step that failed and its error code.
- VATS, workshop highlights and item previews no longer turn off upscaling and frame generation until a restart while Windows HDR is on.
- Changing the upscaling quality mode no longer hitches.
- The game no longer crashes at startup under Mod Organizer 2 while shaders compile.
- Ground textures blend across land borders instead of ending in a straight line.
- Distant ground no longer sags by up to 230 units along the edge of the loaded area.
- Ambient light no longer leaves black pixels, and lit surfaces no longer show rare bright specks at low angles.
- Smoke, fire and other effects no longer show broken pixels.
- Hair highlights no longer bloom into white squares.
- Motion blur works on 1.10.163.
- The sun's glare and lens flares fade behind terrain and buildings instead of showing through gaps between distant ridges.
- Wet ground reflects the outdoors after a load or fast travel.
- Black or white water pixels and the shoreline fringe from 0.6.0 are fixed without a water feature on.
- Matte surfaces such as dry grass and roads no longer turn white near lamps or against a low sun with Vanilla PBR.
- Reflections on windows and other see-through objects no longer point the wrong way when the object is turned.
- Nearby lights no longer make glossy surfaces flash or blow out with Vanilla PBR.
- Reflective materials no longer keep the blur and metal tint of an earlier place after you move between interiors and exteriors.
- Flickering fires and lamps no longer have shaking shadows with **Enable Local Shadows** on.
- Lights that appear while custom shaders are off get the right falloff once the shaders are back on.
- Smoke and water behind wall and ceiling lamps no longer light up with **Enable Local Shadows** on.
- Lamp reflections on water are no longer three times too bright, and lights set to skip water no longer reflect on it.
- Effects on the held weapon, such as the Cryolator's vapor, take light from where the weapon is instead of the wall behind it.
- Shadows move at once after a time change and after fast travel. Terrain shadows took a few seconds to catch up.
- Light and shadows come from the sun again in sky-lit interiors with a north rotation.
- Glass, smoke and reflections no longer glow in dark interiors with a view of the outside, such as the Museum of Freedom.
- Light and shadows no longer come from overhead at dawn after a moonless night.
- Lightning no longer moves shadows, and its flash lights the scene from the sky.
- Godrays no longer dip between the sun and the moon with **Fade Volumetric Lighting** off.
- The previous sky's cloud shadows no longer flash on the ground after a load, after leaving an interior or when Cloud Shadows turns back on.
- Smoke, fog and mist darken under clouds, with Terrain Shadows off too.
- Foliage in shadow no longer catches sunlight with Skylighting, and shadow edges on leaves flicker less with Volumetric Shadows.
- Live reflections in shaded places are no longer slightly too dark below native resolution.
- Sky reflections and ambient light no longer drop out after a long camera jump, such as a VATS kill cam.
- Water no longer shows outdated reflections for a few frames when it comes back into view.
- Reflections no longer pick up points floating at the edges of objects.
- Skin blur no longer blurs the bounce light from Screen Space GI, no longer skips some meshes, and leaves first-person skin alone when `bScreenSpaceSubsurfaceScattering=0`.
- Bounce light is no longer lost with the experimental HQ specular on, and minimizing the window no longer drops Screen Space GI.
- Terrain Variation no longer shows a seam every four cells, and also covers landscape textures from mods.
- An interrupted water cache build runs again on the next launch. Its worldspaces used to stay on vanilla distant water.
- Distant water follows the same land height as the game when several plugins edit a cell.
- Bright sight dots no longer spread a square glow over the weapon in HDR.
- The scanline highlight in loot, barter and cooking menus covers only the item again.
- Screenshots without the interface work while the game is paused.
- Weathers picked in the CS Editor show while the menu is open, and radiation storms show the right sky effect. The sky could turn magenta before.
- The sky, sun and shadows follow the **Game Time** slider while you drag it.
- One unreadable value in the settings file no longer turns off a feature. It resets to its default with a warning. Presets skip such values, and an invalid light file is skipped.
- An unreadable hotkey no longer disables the whole menu.
- Presets, plugins, light files and heightmaps with names outside the Windows language setting load.

### Removed
- Terrain Variation's option for distant terrain.

### For Mod Authors
- A `.csskin.json` file beside a skin texture gives it its own look in Advanced Skin. Files made for Skyrim CS load too.
- A `thickness` texture in a skin material file lets light shine through thin skin such as ears.
- A character file gives the player or one NPC their own skin settings and textures. `docs/authoring/skin.md` has the format of both files.
- **Reload shaders on save** in Advanced > Shader Cache shows edited shader files in the running game. A file that fails to compile keeps the last working shader and names the error.
- Advanced > Shader Blocking lists the shaders in view and draws one as the game's own.
- The Performance Overlay's draw-call table can switch the custom shaders of one shader type off and on. While the overlay is hidden, draw calls are not timed.
- **Development Conditions** in the CS Editor sets a repeatable test scene. **Show Weather Window** (Shift+F10) keeps weather details on screen while you play.
- The Debug section of Wetness Effects can force wetness, puddles and rain. The one in Screen Space GI can show bounce light, radiance, depth, normals and accumulated frames.
- The Debug section of Upscaling lists the versions of the installed DLSS and FSR files.
- The Remote Control page shows the DevBench address, the last request and the last 8 Nsight Perf captures.
- `communityshaders.frames` records every frame's time, passes, shader compiles and cell loads, and names the slowest frames.
- Each capture in the RenderDoc list has a Delete button.

## [0.6.0] - 2026-12-01

### Added
- **HDR Display**: HDR10 output with paper white, peak brightness and interface brightness settings. It works with DLSS, FSR, frame generation, ReShade and screenshots, and needs borderless windowed mode with Windows HDR on at launch.
- **Vanilla PBR**: Vanilla materials get GGX highlights. With Dynamic Cubemaps, reflective surfaces reflect the live world and keep their authored strength, blur and metal tint.
- **Screenshot**: Print Screen saves a PNG, or an HDR PNG while HDR Display is on. Crops, capture without the interface and copy to clipboard are optional.
- Home > Compatibility lists conflicting mods and the features they turned off.
- Light Limit Fix can shadow smoke, fire, other effects and water from lamps. **Enable Local Shadows** is off by default.
- **Water Normal Mip Bias** in Water Effects reduces glitter on distant ripples with TAA, DLSS and FSR.
- **Still Capture Interval** in Skylighting runs its sky capture every 8th frame while the camera stays put. 1 restores every frame.
- **Measure CS cost** in the Performance Overlay reports how much frame time the custom shaders take.
- Grass swaying in the wind has motion vectors.

### Changed
- A conflicting mod turns off only the features it overlaps instead of all of Community Shaders. ENB and the standalone Cloud Shadows still turn everything off.
- Upscaling Custom turns off HDR Display, Upscaling, Frame Generation and RenderDoc. RenoDX turns off HDR Display.
- Isotope 1.4.0 and later runs alongside Community Shaders while its Hosted Presentation setting is on.
- DLSS and FSR upscale before the tonemap, so effects such as depth of field run at output resolution.
- Input latency and video memory use are lower without frame generation.
- Turning frame generation on or off, or changing its method, applies at the next launch.
- The DLSS preset defaults to K, which costs less at Performance and Ultra Performance. **NVIDIA default** restores NVIDIA's choice for each mode.
- Reflective surfaces keep their authored reflections with Dynamic Cubemaps and Image Based Lighting. **Live Environment** in Vanilla PBR replaces `material_reflections`.
- Sky reflections show distant land below the horizon, and distant trees shimmer less in them.
- Screen-space reflections on water use Skyrim CS's tracer with Dynamic Cubemaps, and work on 1.10.163.
- Skylighting, Image Based Lighting, Subsurface Scattering and Screen Space GI cost less GPU time. Dynamic Cubemaps costs less while no water is on screen.
- Skylighting costs much less CPU time in dense exteriors.
- Screen Space GI is smoother at half and quarter resolution, and trails less while you turn or move.
- Contact shadows also darken the sun's soft rim lighting.
- Turning off custom shaders or a shader target suspends the features that need them. They used to fail until a restart.
- Presets need setting names written the way the config file writes them. Older presets with lowercase names no longer load.
- The Profiling page holds the Performance Overlay settings, and the overlay can hide pass groups you choose.

### Fixed
- Features load when another mod hooks the same engine calls.
- FSR 3 ghosts less on fire, smoke and particles, and DLSS and FSR ghost less on water. TAA no longer shimmers on plants under nearby water.
- Depth of field, reflections, subsurface scattering and skylighting are correct across the whole screen on 1.10.163 with Upscaling.
- FSR and DLSS no longer turn off when video memory runs over budget.
- Lens flares no longer show through some objects with DLSS or FSR.
- The sky no longer shows a fixed dither grid with TAA, DLSS or FSR.
- Meshes with broken normals no longer cause flickering black boxes.
- Screen Space GI, Skylighting and Dynamic Cubemaps no longer smear the previous view after a camera cut or teleport.
- Sky light no longer leaks under roofs, awnings and overpasses, and held weapons no longer block it.
- Ambient light no longer flickers when the player jumps.
- Sky reflections and ambient light no longer drop out for a few frames.
- Screen-space reflections look vanilla while Dynamic Cubemaps is switched off, and water keeps vanilla strength until its cubes are ready.
- Water under bridges, docks and roofs no longer reflects open sky in the distance.
- Interiors with a view of the outside no longer draw distant water.
- Effects and water keep their lights after the resolution increases, and negative lights darken them.
- Lights return to their vanilla radius while Light Limit Fix's shaders are off.
- Changing **Slices** or **Steps** in Screen Space GI no longer changes how strong the ambient occlusion is.
- Stray dark pixels from Screen Space GI are gone, and **HQ Specular IL** is no longer too bright.
- Terrain shadows follow the sun after waiting, sleeping or fast travel.
- A dark flat square no longer covers the view when the sun is below eye level.
- Shadows finish their fade between sun and moon when you cross into another cell, and the alternate sun path no longer jumps at midnight.
- Saving settings keeps edits made to the TOML while the game runs, and never overwrites a broken file.

### For Mod Authors
- `communityshaders.perf` measures what Community Shaders costs, or compares any live setting, with an error bar.
- `communityshaders.devflags` lists, sets and resets named runtime switches.
- Profiler rows are self time, and the Direct3D 12 passes of Upscaling and Frame Generation are timed.

## [0.5.1] - 2026-11-04

### Added
- Home shows what is new in the latest major release.

### Changed
- Community Shaders turns itself off and shows a message when doodlum's standalone Upscaling is installed. The two crash together.
- The main menu is ready several seconds sooner with Unified Water. **Regenerate Caches** rebuilds on the next launch.
- Lights on effects and water, Burley subsurface scattering and DLSS cost less GPU time.
- Menu pages group their settings into panels.
- Shaders compile when first drawn with `background_compilation` on, instead of at startup.
- The Performance Overlay smooths FPS every frame and shows the time blocked in Present. **Update Interval** is now **FPS Smoothing**.

### Fixed
- Upscaling and Frame Generation no longer crash at startup, and keep working when the game window is resized.
- Frame Generation no longer freezes at startup on cards without DLSS Frame Generation, such as the RTX 30 series.
- The game no longer exits at loading screens with Anti-Lag 2.
- Water with zero specular, glare or fog power no longer shows black or white pixels.
- The player no longer stands in a darker square in third person.
- Glass and other effects no longer show as a gray patch in fog with **Fog Mix** above 0.
- Smoke, fire and other effects keep their own color in shadows.
- Turning Sky Sync off restores the default sky rotation.

### For Mod Authors
- The Profiling page, each feature's Debug timings and the remote inspect tool work without the overlay open.
- Shaders compile with debug info while RenderDoc is loaded.

## [0.5.0] - 2026-11-02

### Added
- **Subsurface Scattering**: Light spreads through skin instead of using the vanilla blur. The vanilla character light is off by default, and a setting turns it back on.
- **Sky Sync**: Sun and moon light, shadows and godrays follow the bodies in the sky. An alternate sun path and moonlight at night are optional.
- **Terrain Blending**: Terrain blends into objects that sink into it, which removes the hard seam.
- **Volumetric Shadows**: Sunlight wraps softly around surfaces, and water and effects take sun shadows.
- **Cloud Shadows**: Clouds shade the sun on terrain, objects and water.
- **Latency Reduction**: NVIDIA Reflex, or experimental AMD Anti-Lag 2 on Radeon cards. Anti-Lag 2 needs Upscaling or Frame Generation.
- The Profiling page shows the GPU and CPU time of each pass.
- The shader cache has a size limit, 4096 MiB by default.

### Changed
- Light Limit Fix replaces Inverse Square Lighting. Effects and water receive every nearby light instead of at most 4 or 7, and lights without authored data keep their vanilla falloff unless you opt in.
- Shaders compile at startup behind the main menu's loading spinner instead of stuttering in game. `background_compilation` lets you play while they compile.
- Community Shaders turns itself off and shows a message when the standalone Motion Vector Fixes or Dynamic Cubemaps F4 is installed. It includes both.
- Image Based Lighting applies in interiors.
- Terrain parallax is on by default, and landscape without a height map stays flat.
- Live reflections on materials default to a strength of 0.25.
- Water that had no reflections reflects the surroundings with Dynamic Cubemaps on.
- Distant water, Terrain Blending, Skylighting and Screen Space GI cost less. Features switched off in the menu no longer cost CPU time on every draw.
- Each feature's debug views and profiling share one Debug section.
- Presets save and apply every feature's settings.
- The Reflex settings have new names and reset to their defaults.

### Fixed
- An occasional crash at startup while shaders compile is gone.
- Grass and fine detail no longer flicker with DLSS and FSR below native resolution.
- Ambient occlusion from Screen Space GI no longer flickers.
- Skylighting no longer shows a bright patch around the player with 1 or 3 sun shadow cascades.
- Interiors such as the Concord Speakeasy no longer draw outdoor water over the room.
- The Pip-Boy and inventory effects no longer take shadows from the sun.
- Sky reflections include clouds on every side.
- Parallax skips textures that hold no height map, such as weapon grunge masks.
- LOD Blending changes nothing while it is off.
- A weather picked in the CS Editor stays, and unlocking the weather keeps the current one.
- Values outside the allowed range in the config file are clamped instead of turning off the feature.

### Removed
- `DisableInInteriors` in Image Based Lighting.

### For Mod Authors
- `diagnostics.frame_annotations` names engine passes, draws and render targets in GPU captures.
- `communityshaders.nvperf` reads Nsight Perf GPU counters for each render pass. It is NVIDIA only and needs a build with `--nvperf_sdk`.
- Feature shaders receive their inputs on every engine draw route, including instanced and particle draws.
- Unknown keys and sections in the config file are logged as warnings.
- Clear All Captures only touches `.rdc` files in the capture folder.

## [0.4.1] - 2026-10-22

### Added
- **Engine Cube Size** in Dynamic Cubemaps sets the resolution of distant reflections. They stay stable at 1024 or more.

### Changed
- The menu groups features into Skyrim CS's categories.
- ReShade works with Upscaling and Frame Generation. Its effects apply before the interface and are included in generated frames.

### Fixed
- The game no longer crashes at startup on cards limited to Direct3D 11 feature level 11.0.
- DLSS no longer falls back to TAA after fast travel or entering and leaving interiors.
- Water reflections of distant land no longer scramble while you walk.
- Interiors no longer show a stray water plane.

## [0.4.0] - 2026-10-18

### Added
- **Skylighting**: Ambient light follows how much of the sky a spot can see.
- **Unified Water**: Distant water matches the water near you.
- **Image Based Lighting**: Ambient light and fog take their color from the sky and surroundings. It needs Dynamic Cubemaps and is off until `EnableIBL` is set.
- **Terrain Variation**: Landscape textures no longer repeat in a visible grid.
- **CS Editor**: A weather picker, weather lock, time controls and weather overrides.
- Extended Materials has parallax, terrain height blending and parallax shadows. Object parallax needs a height map in the alpha channel of the `_s` texture.
- Upscaling has NVIDIA Reflex controls. Low latency mode is on by default.
- Terrain Shadows includes heightmaps for the base game and DLC worldspaces.
- Every feature can be switched live, except Frame Generation, Inverse Square Lighting, Performance Overlay, RenderDoc and Upscaling.

### Changed
- Water reflects the live surroundings nearby and distant land farther out.
- The Performance Overlay starts hidden. F10 shows it.
- Lights without authored data take their size from the vanilla falloff.
- The menu's settings pages have sections, plots and reset indicators.

### Fixed
- Screen-space reflections show on water and glossy surfaces, with Screen Space GI and upscaling on too.
- A faint vertical seam at DLSS and FSR Quality is gone.
- Loading a save no longer gives a black screen with FSR 4 frame generation.
- Shorelines no longer leave a fringe on first-person hands and weapons.
- Diamond City and other open-sky worldspaces are no longer treated as interiors.
- Cached shaders are checked again after an update.

### Removed
- Exponential Height Fog, until Skyrim CS releases it.

### For Mod Authors
- The DevBench bridge lets external tools read and change settings, pick debug views and request RenderDoc captures.
- RenderDoc writes one file per frame, with names that stay unique across sessions.
- Hooks use Microsoft Detours and log other mods' hooks on the same targets.

## [0.3.1] - 2026-10-05

### Fixed
- The menu and Performance Overlay load with DearModdingUI 0.2.0 and later.

## [0.3.0] - 2026-10-05

### Added
- **LOD Blending**: Brightness and gamma controls for distant terrain and objects.
- Water Effects has water parallax.
- The Performance Overlay has Skyrim CS's profiler and A/B comparison, with GPU timings for every feature.
- Reflective materials reflect the live surroundings with Dynamic Cubemaps. `material_reflections` sets the strength.
- Shader ownership can be changed in Advanced and applies at once.

### Changed
- Exponential Height Fog, Terrain Shadows, caustics and Screen Space Shadows use Skyrim CS's versions. Terrain Shadows still needs a heightmap exported with xLODGen.
- First-person hands and weapons cast contact shadows.
- Some settings of Terrain Shadows, Screen Space GI, Inverse Square Lighting and RenderDoc have new names.
- Community Shaders loads and renders on 1.10.163. Only 1.11.240 is officially supported.

### Fixed
- Fog and terrain shadows no longer leak into views such as item previews.
- Effects that build up over several frames no longer reuse old data when the camera is unavailable.

### Removed
- Wetness Effects.

## [0.2.1] - 2026-09-30

### Added
- **Screen Space Reflections** in Dynamic Cubemaps turns screen-space reflections off on all surfaces.

### Changed
- Post-processing uses the game's own shaders, except for screen-space reflections.

### Fixed
- Screen-space reflections fade at the screen edges like vanilla with Upscaling.

## [0.2.0] - 2026-09-29

### Added
- The changelog can be read in the menu.

### Changed
- Screen Space GI has Skyrim CS's denoiser, resolution modes and a switch for vanilla SSAO. Ambient occlusion is stronger in interiors by default.
- Wetness Effects has Skyrim CS's rain timing, shore wetness and puddles.
- The Performance Overlay shows by default when loaded.

### Fixed
- First-person hands and weapons are no longer darkened by Screen Space Shadows.
- Dynamic Cubemaps no longer puts flat silver reflections on surfaces that are not water or wet.
- Upscaling scales depth and refraction again.
- Decals, static objects, grass and lighting match vanilla where they should.

### For Mod Authors
- RenderDoc captures the game's frame with Frame Generation loaded, and finds the installed RenderDoc by itself.

## [0.1.1] - 2026-09-27

### Added
- A warning on Linux and Proton when Wine's own shader compiler is in use. Features need a Windows 10 `d3dcompiler_47.dll`.

### Changed
- The Upscaling and Frame Generation pages say that they need borderless windowed mode, and that RenoDX and Special K HDR do not work with them.

### Fixed
- Exclusive fullscreen no longer gives a black screen with Upscaling or Frame Generation loaded. It uses TAA without frame generation.
- Shaders that fail to compile no longer compile again every frame.

## [0.1.0] - 2026-09-27

### Added
- Initial release.
