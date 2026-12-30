# Changelog

## Unreleased

- Frame Generation: the game's own TAA stays on when Upscaling is off at startup.
- Rendering: with the game's own TAA on and Upscaling off at startup, hair, wet surfaces, grass and the sky no longer show a fixed noise pattern.
- Effects 11: an optional .fx file can replace the cinematic tone curve, including during fades.
- Effects 11: brightness and gamma controls adjust the scene before the effect runs.
- Effects 11: you can switch to the effect's original processing technique without reloading the file.
- Effects 11: an optional SDR post-pass can run after the tone curve and before the cinematic fade.
- Effects 11: presets that grade the image can skip the game's color filter.
- Effects 11: the cinematic effect and its post-pass can read scene depth.
- Menu: the Home page and the log list shader files that are missing or differ from this release, for example after another mod overwrote them.
- Menu: Undo and Redo, in every feature page's title row and on Ctrl+Z and Ctrl+Y, step through feature setting changes, Reset to Defaults and Scene Override edits. A value you had not set yourself goes back to the preset or default.
- Menu: each feature page shows the GPU time its own passes take per frame, colored by cost.
- Performance Overlay: pick one of five styles, Classic (redesigned), OSD, Compact Bar, Analysis or Minimal, with a target FPS, value colors and stutter highlights. The window fits its content.
- Presets: several presets can be on at once, in an order you pick, and your own changes always win over them. Enable replaces Load, Use Preset Values drops your changes to what a preset sets, and the page shows conflicts, missing features and version warnings. Older preset files keep working; a preset with Auto-load on boot becomes an enabled preset.
- Presets: Export saves the features you pick, with their scene overrides, an author, a version and a description. The file also lists the plugins those overrides need.
- Frame Generation: the view through reflex sights and other clear weapon glass no longer doubles while you turn.
- Frame Generation: the menu shows the display's refresh rate and warns below 120 Hz, where VSync halves the real frame rate.
- Frame Generation: Match refresh rate, on by default, caps real frames with VSync off so generated output matches the display, never below 60 FPS.
- Upscaling: Frame Rate Limit works on every graphics card and with every frame generation method. It did nothing on NVIDIA cards with FSR frame generation.
- Menu: Esc on the main menu unlocks Continue, Load and New Game while shaders still compile, for that launch only.
- Upscaling: a warning appears when DLSS is selected and the resolution is above its limit of 8192 pixels on either side, as in Skyrim CS.
- Upscaling: the Debug section lists the versions of the installed DLSS and FSR files.
- Subsurface Scattering: with Screen Space GI on, the skin blur no longer blurs its bounce light and shading, as in Skyrim CS.
- Shader Fixes: ground textures blend across land borders instead of ending in a straight line, as in Skyrim CS.
- Shader Fixes: distant ground no longer sags by up to 230 units along the edge of the loaded area.
- Real Rain: rain falls as refractive drops that catch the sun and nearby lamps and lean with the wind, as in Skyrim CS. Dynamic Cubemaps adds reflections. Enable Gusts, Enable Shells and Rain Curtains add gust sheets, haze and distant storm curtains.
- Wetness Effects: character hair shines in the rain instead of only getting darker, as in Skyrim CS. The Skin Wetness slider sets how much.
- Advanced Skin: new feature ported from Skyrim CS. Skin gets a broad and a tight highlight, soft fuzz at the edges, pores and, with Wetness Effects, a water film in the rain, faces included.
- Hair Specular: hair takes more of its own color at soft shadow edges, as in Skyrim CS.
- Wetness Effects: raindrops draw rings on rivers, lakes and the sea. With Skylighting on, the rings fade out under cover. They replace the game's ripple meshes; Enable Vanilla Ripples brings those back.
- Wetness Effects: the Debug section can force surface wetness, puddles and rain, indoors too. Nothing is saved.
- Screen Space GI: the Debug section can also show bounce light, radiance, depth, normals and accumulated frames.
- RenderDoc: each capture in the list has a Delete button.
- Remote Control: the page shows the DevBench address with a copy button, and the last request with its age.
- Remote Control: the Nsight Perf section keeps the last 8 captures and opens their CSV file or its folder.
- Remote Control: the `communityshaders.frames` tool records every frame's time, passes, shader compiles and cell loads, and names the slowest frames.
- Menu: for shader authors, Advanced > Shader Cache > Reload shaders on save shows edited shader files in the running game. A file that fails to compile keeps the last working shader and names the error. Off at every start.
- Menu: for shader authors, Advanced > Shader Blocking lists the shaders in view and draws one as the game's own, with a click or Page Up and Page Down. Off at every start.
- Performance Overlay: click a shader type in the draw-call table to switch its custom shaders off and on. The choice lasts until you quit.
- CS Editor: Scene Overrides change feature settings by time of day, in interiors and by place (worldspace, location type, region, location or cell), next to the weather overrides. Your own settings return when you leave.
- CS Editor: weather overrides also cover Cloud Shadows, Screen Space GI, Screen Space Shadows, Skylighting, Subsurface Scattering, Wetness Effects and Real Rain. IBL's saved weather profiles keep working.
- CS Editor: weather changes ease in and out, and Weather Transition Length makes them up to 10 times shorter or longer.
- CS Editor: the Development Conditions button sets a repeatable test scene: fast movement, AI off, time paused at noon and clear weather.
- CS Editor: Show Weather Window keeps weather details on screen while you play (Shift+F10).
- CS Editor: the Lights page edits loaded lights live, one at a time or every light of a form. It needs Light Limit Fix and saves to `Lights\CSEditor.toml`.
- CS Editor: the page also opens as a window over the running game (Ctrl+F10), with a free camera and light markers you can click.
- CS Editor: colors open a popup with sliders, a hex box, favorites and recent colors.
- CS Editor: the Records page edits weathers, interior lighting, visual effects and precipitation. Presets can include the edits.
- CS Editor: the sky, sun and shadows follow the Game Time slider while you drag it.
- CS Editor: with Accelerate Weather Change on, a picked weather shows while the menu is open. The sky turned magenta until the menu closed.
- Wind: new feature ported from Skyrim CS. Storm wind wanders, turns and lulls, gusts sweep across the grass, and grass, nearby trees and cables turn with the wind.
- Terrain Shadows and Sky Sync: shadows move at once after a console or script time change of more than a game minute and after fast travel, as in Skyrim CS. Terrain shadows took a few seconds to catch up after changes of up to 15 game minutes.
- Sky Sync: Override Sky North turns the sky, the sun's path and its shadows to a heading you choose.
- IBL: weather profiles can also set DALC Mode, both distance fallback options and Preserve Fog Luminance.
- Menu: Advanced > Shader Cache switches playing while shaders compile and sets the cache size limit.
- Light Limit Fix: with Enable Local Shadows on, the shadows of flickering fires and lamps no longer shake.
- Shader Fixes: surfaces in full sun shadow skip the sun's highlight math, which saves GPU time with the same picture.
- Terrain Blending: terrain more than 1024 units away draws once instead of three times.
- Cloud Shadows: soft fog and mist volumes darken under clouds even with Terrain Shadows off.
- Light Limit Fix: effects attached to the held weapon, such as the Cryolator's frost vapor, take light and shadow from where the weapon is, not from the wall behind it.
- Screen Space Shadows: nearby lamps, candles and fires cast small contact shadows. Needs Light Limit Fix; the menu has a switch and a strength slider.
- TruePBR: new feature ported from Skyrim CS. Meshes, landscape, decals, grass, hair and item previews take physically based materials from PBR BGSM files, with parallax, clear coat, fuzz, subsurface, foliage and glints; the menu edits them live and saves them.
- Dynamic Cubemaps: water reflections bend half as much with the waves, as in Skyrim CS, so shoreline reflections hold together better.
- Vanilla PBR: metal highlights and live reflections take the metal's own texture color. The Metal Tint slider sets the strength, and 0 restores the old look.
- Skylighting: with upscaling below native resolution, Vanilla PBR's live reflections in shaded places are no longer slightly too dark.
- Path Tracing: new feature. Creation Engine Raytracing supplies hardware path tracing with optional DLSS Ray Reconstruction.
- Shader cache: shaders that expand to the same code compile once. The first launch after this update rebuilds the cache.
- Better Grass: new feature. Grass grows 8 cells out (Far Grass Radius goes up to 16), stays out of rocks, roads, floors and walls, and thins out where it looks small. Distant clumps use the grass mod's LOD models from meshes\LOD\Grass, named as in Skyrim CS, or a simpler version made from its own meshes (Far Clump Pixel Size), and hidden grass is no longer drawn.
- Shader cache: while the main menu waits for shaders, they compile on nearly all CPU threads instead of half.
- Shader Fixes: in places with 40 or more visible lights, the lighting pass for them runs about 20% faster, with the same picture.
- Screen Space GI: turning the effect off frees its textures, about 464 MiB at 4K.
- File handling: presets, plugins, light files and heightmaps with names outside the Windows language setting no longer break loading.
- Menu: Numpad * switches all custom shaders off and on, to compare with the stock look. The choice lasts until you quit.
- Menu: Advanced > Logging opens the folder with the log file for bug reports.
- HDR Display: the menu shows the peak brightness your display reports, and the Peak brightness slider gives the common 400 to 2,000 nit range half its width.
- Performance Overlay: it stays on after a restart, and the menu can switch it like the hotkey. While it is hidden, draw calls are no longer timed.
- Performance Overlay: the frame generation graph starts empty after frame generation turns back on.
- Unified Water: a cache build that gets cut short now runs again on the next launch, so its worldspaces no longer stay on vanilla distant water.
- Unified Water: distant water now follows the same land height as the game when several plugins edit a cell.
- Skylighting: about a second in any interior frees about 120 MiB of video memory.
- Skylighting: with Volumetric Shadows on, sunlight through foliage and skin edges follows the soft shadow, so shadow edges on leaves flicker less.
- Screen Space GI: bounce light keeps an even brightness across surface angles, shows less noise during camera turns and has the right color strength.
- Extended Materials: object parallax no longer skips thin details and parallax shadows have softer edges; landscape height blending fades out with distance.
- Terrain Variation: the varied tiling no longer shows a seam every four cells. The option for distant terrain is gone, as in upstream.
- Shader Fixes: after a load or fast travel, wet ground reflects the worldspace's outdoor cube instead of the eye cube.
- Wetness Effects: new feature. Rain wets surfaces per pixel: covered spots stay dry, flat ground gathers puddles with ripples and splashes, walls carry running water and shores stay wet. Puddles, painted ones included, reflect the scene like water. Held items, metal and clothes keep their own finish under the rain.
- Sky Sync: in a cell with a north rotation, such as a sky-lit interior, light and shadows come from the sun again.
- Grass Collision: new feature. Grass bends under the player and nearby actors and eases back after they pass.
- Hair Specular: new feature. Opaque hair gets Marschner highlights, light passing through strands, screen-space self-shadowing, and ambient and Screen Space GI bounce light that follow the strands.
- Sky Sync: with Fade Volumetric Lighting off, godrays no longer dip when the light passes between the sun and the moon.
- Menu: checking Wumbo on the Home page now throws a rainbow party with confetti and a WUMBO! stamp.
- Vanilla PBR: nearby lights no longer make glossy surfaces flash or blow out; highlights stop at vanilla's brightness limit.
- Light Limit Fix: lamp reflections on water are no longer three times brighter than vanilla, and lights set to skip water no longer reflect on it.
- Upscaling: with DLSS or FSR at the waterline, the view above the water now fills the screen instead of a top-left rectangle.
- Upscaling: when the upscaling and frame generation presenter cannot start, the menu now shows which step failed and its error code.
- HDR Display: bright sight dots no longer spread a square glow over the weapon when aiming.
- Shader Fixes: the sun glare and lens flares fade behind terrain and buildings instead of showing through gaps between distant ridges.
- HDR Display: the sun and its glare brighten toward the display's peak brightness.
- Unified Water: the settings note no longer says shader ownership changes need a restart; they apply live.
- Settings: an unreadable value in FO4CommunityShaders.toml now resets to its default with a warning instead of turning off the feature; an unreadable Image Based Lighting weather override is dropped instead; presets skip such values instead of failing to apply.
- Menu: an empty or unrecognized hotkey setting no longer disables the whole menu; that hotkey starts unbound instead.
- Light Limit Fix: an invalid `Lights\*.toml` file is now skipped with a warning instead of turning off the whole feature.
- Light Limit Fix: lights that appear while custom shaders are off, such as during a Performance Overlay A/B run, get inverse-square falloff once they are back on.
- Dynamic Cubemaps, Image Based Lighting: sky reflections and ambient no longer drop out for a few frames after a long camera jump, such as a VATS kill cam or `player.setpos`.
- Light Limit Fix: with local shadows on, smoke and water behind wall and ceiling lamps no longer light up.
- Cloud Shadows: after a load or leaving an interior, the previous sky's cloud shadows no longer flash on the ground for a few frames.
- Sky Sync: at dawn after a moonless night, light and shadows no longer come from overhead before swinging to the sun.
- Sky Sync: lightning no longer moves shadows, and its flash lights the scene from the sky instead of the sun or moon.
- Dynamic Cubemaps: water reflections no longer show an outdated cube for a few frames when water comes back into view.
- Unified Water: a failed water cache generation now shows an on-screen message.
- Subsurface Scattering: with `bScreenSpaceSubsurfaceScattering=0` in `Fallout4Prefs.ini`, first-person skin is no longer blurred.
- Vanilla PBR: envmapped materials no longer keep a previous envmap's reflection blur and metal tint after moving between interiors and exteriors.
- Skylighting: foliage and other back-lit surfaces in shadow no longer catch sunlight through their soft, rim and back lobes.
- CS Editor: an instant change between two weathers with sky effects, such as radiation storms, shows the new weather's effect instead of keeping the old one.
- Terrain Variation: mesh support also covers meshes that share a texture with the landscape surface, including mod landscape textures outside the vanilla folders.
- Subsurface Scattering: skin on a mesh with a fixed or empty bound is no longer left unblurred.
- Cloud Shadows: lit effects such as smoke and mist take cloud shadows from the sun.
- Frame Generation: new Interpolate UI setting generates frames from the final image, so the interface moves at the output frame rate.
- Shader Fixes: new default-loaded feature for vanilla shader bugs; ambient lighting no longer leaves black pixels, lit surfaces at grazing angles no longer show rare single-pixel specks, motion blur now works on OG 1.10.163, invalid G-buffer normals no longer reach the SAO, SSLR and deferred composite shaders, hair highlights follow the full strand direction instead of a clamped one, and the 0.6.0 water NaN and shoreline fringe fixes no longer need a CS water feature.
- HDR Display: menus and overlays blend exactly as in SDR.
- Screenshot: capture without the interface now also works while the game is paused.
- Frame Generation: with vsync off, frames no longer wait for vblank when High FPS Physics Fix is absent, so variable refresh rate works in borderless mode.
- Upscaling: when the D3D12 device for DLSS and FSR fails to start, those methods show as unavailable and TAA runs instead of a reduced-resolution image.
- Upscaling: changing the quality mode no longer hitches.
- Upscaling, Frame Generation, HDR Display: exclusive fullscreen (`bFull Screen=1`) presents natively with TAA, without frame generation or HDR output, instead of as a fullscreen-sized window.
- Upscaling: with Windows HDR on, VATS, workshop highlights and item previews no longer turn off upscaling and frame generation until restart.
- Item previews: the scanline highlight in loot, barter and cooking menus covers only the item again instead of the whole screen.
- Screen Space GI: minimizing the game window no longer logs a resource error every frame and drops the effect.
- Cloud Shadows: turning Cloud Shadows back on no longer flashes the previous sky's cloud shadows for a few frames.
- Unified Water: a water cache load that stalls now logs which step it is stuck on every 10 seconds.
- Image Based Lighting: new Reflection Cubemap Distance Fallback settings, on by default, fade distant ambient and fog from the environment IBL to the sky IBL in the Luminance Ratio and Color Ratio DALC modes.
- Effects: with Image Based Lighting, Skylighting or a shadow feature on, lit smoke, steam and fog cards take the scene's sun and ambient light instead of the weather's flat effect lighting color, and darken in dim light.
- Dynamic Cubemaps: reflections no longer pick up points floating between foreground and background at object edges.
- Screen Space GI: with experimental HQ specular on, diffuse indirect lighting is no longer lost.
- Screen Space GI: experimental HQ specular brightness changed; it no longer applies the surface's reflectance twice.
- Grass Lighting: new feature ported from Skyrim CS. Grass darkens toward its roots (Canopy Occlusion), and each patch takes light as a rounded clump, darker on the side facing away from the sun or a lamp (Clump Shading). Brightness darkens vanilla grass that looks too bright.
- Vanilla PBR: dry grass, roads and other matte surfaces no longer turn white near lamps or against a low sun. Min F0 now defaults to 0; a saved value stays.

## 0.6.0

### Highlights

- Three new features: HDR Display for native HDR10 output that works with DLSS, FSR, frame generation and ReShade; Vanilla PBR for GGX highlights and live-world reflections on vanilla materials; and Screenshot for PNG and HDR PNG captures.
- Conflicting mods now turn off only the features they overlap instead of all of Community Shaders, listed under Home > Compatibility; Isotope 1.4.0 and later runs alongside with Hosted Presentation on.
- Upscaling: DLSS and FSR upscale before the tonemap as in Skyrim CS, and without frame generation input latency and video memory use are lower.
- Skylighting: sky light no longer leaks under roofs, and the sky occlusion capture costs much less CPU.

### Changes

- HDR Display: new feature ported from Skyrim CS; outputs HDR10 with paper white, peak brightness and interface brightness settings, and works with DLSS, FSR, frame generation, ReShade (whose effects get the HDR scene) and screenshots. It needs borderless windowed mode and Windows HDR on at launch, then follows Windows HDR while playing; on first launch Enable HDR matches Windows HDR.
- Vanilla PBR: new feature; vanilla materials get GGX highlights, and with Dynamic Cubemaps reflective surfaces reflect the live world, keeping their authored strength, blur and metal tint.
- Dynamic Cubemaps, Image Based Lighting: reflective surfaces keep their authored reflections; `material_reflections` is removed, and Vanilla PBR's Live Environment replaces it.
- Screenshot: new feature ported from Skyrim CS; Print Screen saves a PNG, or an HDR PNG while HDR Display outputs HDR, with optional aspect-ratio crops, capture without the interface and copy to clipboard.
- Compatibility: a conflicting mod turns off only the features it overlaps instead of all of Community Shaders, and Home > Compatibility lists what was found. Standalone Motion Vector Fixes and Dynamic Cubemaps F4 turn off their CS counterparts (and Image Based Lighting); standalone Upscaling (doodlum's, or jarari's Upscaling Custom, which is no longer exempt), standalone Frame Generation and Isotope turn off HDR Display, Upscaling, Frame Generation and RenderDoc; RenoDX turns off HDR Display; standalone Cloud Shadows (Asciim0v), like ENB, turns every feature off.
- Compatibility: Isotope 1.4.0 and later runs alongside HDR Display, Upscaling, Frame Generation and RenderDoc when its Hosted Presentation setting is on; its HDR follows HDR Display's Enable HDR.
- Compatibility: features no longer fail to load when another mod hooks the same engine calls.
- Upscaling: DLSS and FSR now upscale before the tonemap, as in Skyrim CS, so the tonemap and post effects such as depth of field run at output resolution.
- Upscaling: lower input latency and less video memory without frame generation.
- Frame Generation: turning it on or off, or changing its method, now applies at the next launch.
- Upscaling: the DLSS preset defaults to K, which costs less at Performance and Ultra Performance; "NVIDIA default" restores NVIDIA's per-mode choice.
- Upscaling: FSR 3 ghosts less on fire, smoke and particles; DLSS and FSR ghost less on water; TAA no longer shimmers on plants under nearby water.
- Upscaling: on OG 1.10.163, depth of field, dynamic cubemap reflections, water screen-space reflections, subsurface scattering and skylighting are now correct across the whole screen.
- Upscaling/Frame Generation: FSR and DLSS no longer turn off when video memory use exceeds the budget.
- Upscaling: with DLSS or FSR, lens flares no longer show through objects drawn late in the frame.
- Upscaling: the sky's dither pattern now changes every frame, so TAA, DLSS and FSR smooth it out instead of leaving a fixed grid.
- Lighting: meshes with broken normals no longer cause flickering black boxes, most visible with DLSS or FSR.
- Motion Vector Fixes: grass swaying in wind now has motion vectors.
- Screen Space GI, Skylighting, Dynamic Cubemaps: their history restarts after camera cuts, such as dialogue or VATS, and teleports instead of smearing the previous view.
- Skylighting: sky light no longer leaks under roofs, awnings and overpasses.
- Skylighting: weapons and other objects held by actors no longer occlude the sky.
- Skylighting: the sky occlusion capture costs much less CPU in dense exteriors.
- Skylighting: once its probes settle and the camera stays put, the sky occlusion capture runs every 8th frame instead of every frame (Still Capture Interval; 1 restores every frame).
- Skylighting, Image Based Lighting: the deferred composite costs less GPU time.
- Image Based Lighting: sky ambient no longer flickers when the player jumps, most visible on buildings at night.
- Dynamic Cubemaps: sky reflections and ambient no longer drop out for a few frames when a frame skips the sky update.
- Dynamic Cubemaps, Image Based Lighting: sky reflections now show distant land below the horizon too, and reflections of distant trees shimmer less.
- Dynamic Cubemaps: costs less GPU time while no water is on screen.
- Dynamic Cubemaps: screen-space reflections look vanilla again while the feature is switched off.
- Water: with Dynamic Cubemaps, screen-space reflections on water use Skyrim CS's tracer and now work on OG 1.10.163.
- Water: Skylighting applies with Dynamic Cubemaps on, and water under bridges, docks and roofs no longer reflects open sky in the distance.
- Water: reflection strength stays vanilla until Dynamic Cubemaps' cubes are ready.
- Water Effects: Water Normal Mip Bias (default 1) samples distant ripple normals from lower mips, reducing glitter with TAA, DLSS and FSR.
- Unified Water: interiors with a view of the outside no longer draw distant water tiles.
- Light Limit Fix: shadow-casting lights can shadow smoke, fire, other effects and water (`enable_local_shadows`, off by default).
- Light Limit Fix: negative lights now darken effects and water instead of being skipped.
- Light Limit Fix: effects and water keep their lights after the resolution increases.
- Light Limit Fix: lights return to their vanilla radius while its shaders are off.
- Screen Space GI: changing Slices or Steps no longer resets the denoiser history or changes ambient occlusion strength.
- Screen Space GI: half and quarter resolution upsampling is smooth in flat areas instead of blocky and cheaper, and normals line up at those resolutions.
- Screen Space GI: stray over-dark ambient occlusion pixels are gone, indirect light and ambient occlusion trail less while turning or moving, and both cost slightly less, ambient occlusion alone most.
- Screen Space GI: HQ Specular IL no longer over-brightens, and nearby geometry now occludes it.
- Subsurface Scattering: costs less GPU time; it processes only the part of the screen with skin and skips frames where only first-person skin is drawn.
- Screen Space Shadows: contact shadows also darken the sun's soft rim lighting, and stale contact shadows no longer show when the shadow mask cannot be bound.
- Terrain Shadows: shadows update to the new sun position after waiting, sleeping or fast travel.
- Sky Sync: a dark flat quad no longer covers the view when the sun is below eye level, e.g. at night with the alternate sun path.
- Sky Sync: shadow caster swaps finish their fade when crossing exterior cells, and the alternate sun path stays continuous across midnight.
- Shader ownership: turning off custom shaders or a shader target in Advanced suspends the features that need them and resumes them when turned back on, instead of failing them until restart.
- Settings: saving keeps hand edits to the TOML made while the game runs, and a broken TOML is never overwritten.
- Presets: preset keys must match feature config keys exactly; older presets with lowercase keys no longer load.
- Performance Overlay: profiler rows are self time, and A/B results read Frame-capped at the refresh rate or with frame generation.
- Performance Overlay: "Measure CS cost" alternates custom shaders on and off and reports their frame-time cost.
- Profiling: the Profiling page holds the Performance Overlay settings; the overlay can hide chosen pass groups, switched-off features' passes read 0, and Upscaling and Frame Generation's Direct3D 12 passes are timed.
- Remote Control: `communityshaders.perf` measures Community Shaders' cost or compares any live setting with an error bar, screenshots save through the Screenshot feature, and `communityshaders.devflags` lists, sets and resets named runtime switches for candidate code paths.

## 0.5.1

- Compatibility: Community Shaders now disables itself and shows a message when doodlum's standalone Upscaling is installed; it crashes alongside CS, which includes it. jarari's Upscaling Custom is unaffected.
- Menu: Home shows what's new in the latest major release; menu pages group their settings into panels, and each changelog release has its own panel.
- Unified Water: the main menu is ready several seconds sooner on startup; Regenerate Caches now rebuilds on the next launch.
- Upscaling/Frame Generation: no longer crash at startup and keep working when the game window is resized, e.g. with HighFPSPhysicsFix BorderlessUpscale.
- Light Limit Fix: clustered light culling for effects and water is cheaper.
- Subsurface Scattering: Burley mode skips non-skin pixels in its prepass, lowering its GPU cost.
- Effects: smoke, fire and other effects keep their own color under view-ray shadows.
- Sky Sync: turning it off restores the default sky rotation, including after loading a save.
- Water: water forms with a zero specular, glare or fog power no longer produce black or white NaN pixels while a CS water feature is on.
- Upscaling: DLSS motion dilation costs less GPU time.
- Performance Overlay: FPS is smoothed every frame, Avg and 1% low use a 5-second window, Update Interval is now FPS Smoothing, and a Present row shows time blocked in Present.
- Profiling: the Profiling page, feature Debug timings and the remote inspect tool show timings without the overlay open.
- RenderDoc: shaders compile with debug info while RenderDoc is loaded.
- Shader cache: with `background_compilation`, shaders compile when first drawn instead of at startup.
- Frame Generation: saved frame generation no longer freezes at startup on GPUs without DLSS Frame Generation (e.g. RTX 30-series); it now starts right after the first frame.
- Latency Reduction: no longer exits at loading screens with Anti-Lag 2.
- Sun lighting: fixed a darker square around the player in third person; cloud, terrain and contact shadows were applied twice inside the focused shadow pass.
- Image Based Lighting: with Fog Mix above 0, glass and other effects no longer show as a grey patch against the fog when looking toward the sun.

## 0.5.0

### Highlights

- Five new features ported from Skyrim Community Shaders: Subsurface Scattering, Sky Sync, Terrain Blending, Volumetric Shadows and Cloud Shadows.
- Light Limit Fix replaces Inverse Square Lighting: effects and water now receive every nearby light.
- Latency Reduction: NVIDIA Reflex, or experimental AMD Anti-Lag 2 on Radeon GPUs.
- Shaders precompile at startup behind the main menu's loading spinner instead of stuttering in game.
- New Profiling page with Skyrim CS's GPU/CPU pass graph.

### Changes

- Shader ownership: a feature whose shader target is disabled (`enable_shaders` or `[shader_ownership]`) now fails shader-injection validation instead of running without effect; Screen Space GI, Subsurface Scattering and Screen Space Shadows are now validated too.
- Settings: out-of-range values in the config file are clamped to the allowed range instead of failing the whole feature.
- Light Limit Fix: replaces Inverse Square Lighting; the config section is now `[features.LightLimitFix]` and `derive_unauthored_lights` now defaults to off, so converting unauthored lights to inverse-square falloff needs opting in.
- Light Limit Fix: effects (smoke, fire, glow, rain) and water now receive every nearby light instead of at most 4 (effects) or 7 (water); portal-strict lights respect rooms; the magic light limit is lifted; adds a Clustered Lights Count debug view.
- Pip-Boy and inventory effects no longer sample world sun shadows.
- Upscaling: Latency Reduction now picks NVIDIA Reflex or, on Radeon GPUs, experimental AMD Anti-Lag 2; Anti-Lag 2 needs Upscaling or Frame Generation presenting through Direct3D 12.
- Upscaling: DLSS and FSR below native resolution no longer flicker on grass and fine detail.
- Screen Space GI: ambient occlusion no longer flickers, especially without upscaling or with TAA; Temporal Denoiser and Max Accum Frames now apply to it.
- Upscaling: the Reflex settings moved to vendor-neutral `latency_reduction`, `latency_fps_limit_enabled`, `latency_fps_limit` and `latency_use_markers` keys and reset to their defaults.
- Extended Materials: terrain parallax is on by default and renamed Enable Terrain Parallax; landscape layers without a height map stay flat.
- Extended Materials: parallax skips `_s` maps without mipmaps, whose alpha is not a height map (e.g. weapon grunge masks).
- Unified Water: distant water squares of one type and height now draw as a single shape per terrain chunk, cutting water draw calls and CPU time in views over large water.
- Unified Water: interiors such as the Concord Speakeasy no longer draw the outdoor water plane over the room.
- Render thread CPU: shader bindings are resolved once per technique bind instead of every draw, most visibly for water in the deferred composite.
- CS Editor: a weather picked without Accelerate Weather Change is no longer dropped on the next sky update.
- Features switched off in the menu no longer cost CPU time on every draw.
- Skylighting: the sky occlusion capture costs less CPU in dense exteriors; objects fully faded out no longer shade the sky.
- Terrain Blending: terrain away from object edges is shaded once instead of twice, lowering its GPU cost.
- Shader compilation: changing a debug view or clearing the shader cache recompiles the affected variants in the background instead of on first draw.
- Menu: each feature's debug views, diagnostics and profiling now share one collapsed Debug section; Upscaling and Frame Generation drop their Status and Advanced sections, and Screen Space GI's presets and resolution are dropdowns.
- Upscaling: the texture mip bias now reaches every texture sample in Community Shaders' shaders and alpha-tested depth prepass draws, not only anisotropic samplers; the engine's samplers are no longer modified.
- Deferred composite: lower GPU cost with Skylighting and IBL (one shared sky probe fetch) and with Screen Space GI in unblended fog.
- Subsurface Scattering: new feature ported from Skyrim CS; blurs skin with separable or Burley scattering instead of the vanilla blur; turns the vanilla character light off unless enabled in its settings.
- Sky Sync: new feature ported from Skyrim CS; sun and moon lights, shadows and godrays follow the bodies in the sky, with an optional alternate sun path and moonlight at night.
- Terrain Blending: new feature ported from Skyrim CS; blends terrain into objects that sink into it by depth, removing the hard seam; no per-mesh opt-out yet.
- Volumetric Shadows: new feature ported from Skyrim CS; softens the sun's soft, rim and back lighting and shadows the sun on water and effects; Skylighting's sky visibility drives those lobes instead while it is enabled.
- Cloud Shadows: new feature ported from Skyrim CS; clouds shade the sun on terrain, objects and water. Cloud self-shadowing is not ported.
- Dynamic Cubemaps, IBL: the engine reflection cube's side faces now include clouds; they were culled.
- When shaders take over a second to compile, Continue, Load, and New Game wait behind the main menu's loading spinner until they finish, with a progress window when DearModdingUI is installed; set `background_compilation` in `[shader_cache]` (restart required) to play while they compile, with uncompiled shaders rendering as stock. Every stock shader variant a loaded feature modifies now precompiles at startup instead of as the game first draws it.
- Shader cache: `max_size_mb` in `[shader_cache]` caps the disk cache (default 4096 MiB); least recently used shaders are removed first.
- Community Shaders now disables all hooks and features and shows a message when the standalone Motion Vector Fixes (`MotionVectorFixes.dll`) or Dynamic Cubemaps F4 (`DynamicCubemapF4.dll`) plugin is installed; remove them, as Community Shaders includes both.
- Frame annotations: `diagnostics.frame_annotations` (Advanced > Diagnostics, restart required) names engine passes, draws and render targets in GPU captures; RenderDoc captures include every event even if the live toggle is off.
- Performance Overlay: added DeferredComposite timing; A/B results read Valid or Marginal only with samples from both variants.
- Performance Overlay: GPU timings no longer overwrite pending queries, and a pass timed several times in one frame counts as one sample.
- Profiling page and per-feature Profiling sections with Skyrim CS's stacked GPU/CPU pass graph and sortable heat tables; the overlay's CS Render Passes view uses the same graph.
- Dynamic Cubemaps: `material_reflections` now defaults to 0.25; interior water reflects only the live cubemap, and water without the Reflections flag now reflects it too.
- Image Based Lighting: now applies in interiors; the `DisableInInteriors` setting is removed.
- Skylighting: fixed a bright patch around the player with 1 or 3 sun shadow cascades (`iDirShadowSplits`); only 2 were supported before.
- Skylighting: specular and sun soft-shadow sampling now clamp to the probe volume's height as in Skyrim CS, fixing a specular edge at that height.
- Inverse Square Lighting: a derived light radius of zero now falls back to 1, as an undefined one already did.
- LOD Blending: disabling the feature no longer normalizes landscape vertex colors or applies LOD brightness and gamma.
- RenderDoc: the capture list, size and Clear All Captures only touch `.rdc` files in the capture directory.
- CS Editor: unlocking the weather keeps the current weather instead of picking a new one.
- Presets now save and apply every feature's settings.
- Settings: unknown keys and sections in `FO4CommunityShaders.toml` are logged as warnings at startup and on reload, and still ignored.
- Feature shaders now receive their inputs on every engine draw route, including instanced, dynamic, particle and command-buffer draws, not only plain triangle-shape draws.
- Disabling a feature's `enabled` toggle now skips its shader lookups for Skylighting, Screen Space Shadows, Terrain Shadows, Volumetric Shadows, Water Effects, Extended Materials parallax shadows and LOD Blending.
- Lower CPU cost per injected draw: bindings are cached, Extended Materials skips unchanged target rebinds, draw counters run only with telemetry on, and per-shader timings run only while the Performance Overlay needs them.
- Fixed an intermittent crash at startup while shaders compile.
- Remote Control: Nsight Perf GPU counters per render pass ported from Skyrim CS (NVIDIA only, built with `--nvperf_sdk`); adds the `communityshaders.nvperf` tool and a panel on the Remote Control page.

## 0.4.1

- Dynamic Cubemaps: far LOD water reflections no longer scramble while walking; adds an Engine Cube Size setting.
- The menu groups features into Skyrim CS's categories (Display, Utility, Lighting, Materials, Landscape & Textures, Water).
- Upscaling: ReShade (standard `dxgi.dll` install) now works with Upscaling and Frame Generation; effects apply before the UI, are included in generated frames, and receive depth.
- Fixed a startup crash on Direct3D 11 feature-level 11.0 GPUs.
- Upscaling: DLSS no longer falls back to TAA until restart after fast travel or entering and leaving interiors.
- Unified Water: interiors no longer show a stray water plane.

## 0.4.0

- Skylighting: new feature ported from Skyrim CS. Scales ambient diffuse and specular lighting by sky visibility, selects the dynamic cubemap specular by sky visibility, applies sky visibility to water reflections and adds probe and occlusion debug views; it has a live enable toggle.
- Extended Materials: ported Skyrim CS's parallax and terrain height blending, with sun parallax shadows on objects and terrain; object parallax needs a height map in the `_s` alpha channel, and flat height maps are ignored.
- Unified Water: ported Skyrim CS's distance-unified water and distant terrain water tiles with per-cell water types and a live enable toggle; placed water keeps vanilla distance rendering.
- Image Based Lighting: ported Skyrim CS's spherical-harmonics ambient, specular and fog tint from the environment and sky cubemaps, with weather profiles; requires Dynamic Cubemaps, off until `EnableIBL` is set; static IBL is not included.
- Terrain Variation: ported Skyrim CS's stochastic terrain sampling, LOD terrain tiling fix and landscape-textured mesh support, with a live enable toggle; mesh support covers natural landscape textures only, and Extended Materials and TruePBR height and RMAOS consumers are pending.
- Dynamic Cubemaps: water reflects the live cubemap near and the engine cube far, with Skyrim CS's screen-space reflection blend; LOD is rendered into the engine reflection cube (`engine_cube_lod`, default on), new debug views show the cube, and all mips are encoded as BC6H.
- Screen-Space Reflections: water and glossy reflections now appear; SSGI no longer disables the SSLR depth pyramid, and SSLR is correct under DLSS/FSR.
- Inverse Square Lighting: lights without authored data now derive their size from the native falloff shape, light color matches Skyrim CS, each draw uses its own light data, and derived light reach no longer changes with animated dimmers.
- CS Editor: ported Skyrim CS's weather picker, weather lock, time controls and weather overrides; override drags persist.
- Remote Control: added a DevBench bridge that publishes events and lets external tools read and change settings, select debug views live, and request RenderDoc captures.
- Terrain Shadows: ships heightmaps for the base-game and DLC worldspaces; other worldspaces still need an xLODGen export.
- Performance Overlay: starts hidden each session; press F10 (rebindable) to show it, as in Skyrim CS. The frametime graph now scales with resolution and no longer spikes when the menu opens, and A/B deltas are signed as in Skyrim CS.
- Upscaling: added NVIDIA Reflex controls (Low Latency Mode, Boost, Use Markers To Optimize, FPS Limit) as in Skyrim CS; Low Latency is on by default and always forced on under DLSS Frame Generation, off under FSR Frame Generation.
- Upscaling: fixed a faint vertical seam at DLSS/FSR Quality; the Pip-Boy and companion map now render unscaled, DLSS no longer resets every frame while paused with Frame Generation, and the Frame Generation proxy device is created correctly.
- Frame Generation: updated Streamline to fix a black screen when loading a save with FSR 4 frame generation enabled and Gamma 2.2 color inputs.
- Water: the shore blend no longer fringes first-person hands and weapons.
- Screen Space GI: history now resets when the render size changes, as in Skyrim CS.
- Diamond City and other open-sky worldspaces are no longer treated as interiors.
- Hooks now use Microsoft Detours, abort cleanly if installation fails and log other mods' hooks on the same targets.
- Shader cache: cached shaders are revalidated after plugin updates.
- RenderDoc: captures write one file per frame with names that stay unique across game sessions.
- The menu's settings pages have sections, plots and reset indicators.
- Every feature now has a live `enabled` toggle beside `load`, except Frame Generation, Inverse Square Lighting, Performance Overlay, RenderDoc and Upscaling.
- Settings: unknown keys are dropped when a feature's config is rewritten; the Performance Overlay `Position` and `PositionSet` keys are ignored, as the menu saves window layout itself; Frame Generation `detailed_diagnostics` applies on the next launch.
- Exponential Height Fog: removed until Skyrim CS releases it.

## 0.3.1

- Fixed the in-game menu and performance overlay not loading with DearModdingUI 0.2.0. Community Shaders now works with DearModdingUI 0.2.0 and later.

## 0.3.0

- LOD Blending: ported Skyrim CS's LOD terrain and object brightness and gamma controls and terrain vertex-color removal; snow LOD settings are not available.
- Water Effects: ported Skyrim CS's water parallax; it follows the Water Effects `enabled` toggle and leaves vanilla water flat. Caustics now use Skyrim CS's implementation with per-cell water data.
- Exponential Height Fog: now runs Skyrim CS's analytic and volumetric fog pipeline with weather profiles; it has no directional shadow cascade input and no IBL, Skylighting, Cloud Shadows or local-light providers yet.
- Terrain Shadows: now uses Skyrim CS's heightfield shadows and terrain occlusion data; it still needs a user-supplied xLODGen heightmap export.
- Screen Space GI, Dynamic Cubemaps, Inverse Square Lighting, Performance Overlay and RenderDoc now share their implementation with Skyrim CS. The Performance Overlay adds Skyrim CS's profiler and A/B analysis, with GPU timings for every feature pass.
- Dynamic Cubemaps: environment-mapped materials now reflect the live cubemap, blended from the authored cubemap by the new `material_reflections` setting (default 1) and faded out in rain.
- Wetness Effects: removed. Rain-darkened surfaces and wet reflections are no longer provided.
- Screen Space Shadows: now uses Skyrim CS's Bend shaders with a corrected half-pixel lookup; first-person hands and weapons cast shadows as Skyrim CS does, replacing the 0.2.0 exclusion.
- Fixed fog and terrain shadows leaking into secondary-view lighting, and frames without a usable camera or depth now skip temporal processing instead of reusing stale data.
- Shader ownership toggles are editable in Advanced settings and apply immediately, including to feature shader contributions.
- Utility, sky, particle, blood splatter and secondary-view lighting shaders remain stock. Effect and distant tree replacements remain available for fog and terrain-shadow consumers.
- Settings: TerrainShadows replaces `enabled`/`downsample_factor` with `EnableTerrainShadow`; SSGI keys are cased as in Skyrim CS; InverseSquareLighting requires per-light authored opt-in; RenderDoc replaces `multi_frame_count` with `"Capture Frame Count"` and removes `min_free_disk_gib`; the WetnessEffects section is removed.
- Fallout 4 OG 1.10.163: injected shaders now compile and are checked against stock shader output, and Inverse Square Lighting hooks an OG-safe call site. It loads and renders on OG, but only 1.11.240 is officially supported.

## 0.2.1

- Imagespace post-processing now uses the game's own shaders; only screen-space reflections are replaced, with a rebuild that matches vanilla exactly.
- Dynamic Cubemaps: added upstream's Screen Space Reflections toggle, which turns screen-space reflections off on all surfaces.
- Upscaling: screen-space reflections use the rebuilt vanilla shader adjusted for render resolution, replacing a decompiled copy, so they fade at screen edges like vanilla; updated Streamline with a fix for an exception in its app denylist check.

## 0.2.0

- Added an in-game changelog.
- Screen Space Shadows: first-person hands and weapons are no longer darkened.
- Performance Overlay: now shows by default when loaded.
- Screen Space GI: ported upstream's GI integration, denoiser, resolution modes and vanilla SSAO toggle; indirect light now composes in linear space where the game forms diffuse light, respects vertex AO, and has a stronger AO default for interiors lit by placed lights.
- Dynamic Cubemaps: ported upstream's capture pipeline and limited reflections to water and wet surfaces as upstream does, fixing flat silver reflections elsewhere.
- Wetness Effects: ported upstream rain timing, shore wetness, weather puddles and film roughness.
- Upscaling: restored the depth and refraction upscale pass, which was silently skipped.
- Fixed several reconstructed engine shaders that did not match vanilla output, including decals, static objects, grass, tiled lighting and sunlight with Screen Space Shadows disabled.
- RenderDoc: captures the game frame when Frame Generation is loaded, loads with the feature and finds the installed RenderDoc automatically.
- OG and NG runtimes: every engine path now has addresses; still untested, only 1.11.240 is supported.

## 0.1.1

- Fixed a black screen in exclusive fullscreen when Upscaling or Frame Generation was loaded; exclusive fullscreen now keeps native presentation and falls back to TAA without frame generation.
- Noted the borderless windowed requirement on the Upscaling and Frame Generation pages.
- Shaders that fail to compile are no longer recompiled every frame.
- Linux/Proton: warn when Wine's builtin shader compiler is detected; features need a Windows 10 d3dcompiler_47.dll.
- Clarified native HDR mod support: RenoDX and Special K HDR do not work with Upscaling or Frame Generation.

## 0.1.0

- Initial release.
