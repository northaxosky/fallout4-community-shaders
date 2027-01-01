# Post Processing

Set `load = true` under `[features.PostProcessing]` in `FO4CommunityShaders.toml` and restart Fallout 4.
Open **Display > Post Processing** to adjust the image. The same controls live under
`[features.PostProcessing.settings]`.

The default grade keeps the GT7 calibration and vignette. **Tone mapper** selects a curve.
Choose **GT7 (original)** for the upstream curve. **OpenDRT** offers eight looks and thirteen
tone scales. Applying a look sets the tone scale as well. Apply a separate tone scale afterwards
to override it.

**Use Fallout 4 image space** selects the game's filmic curve, restores the game tint and
cinematic controls and resets exposure compensation. It turns on outdoor image-space metering
with the default 35% histogram blend and centre sampling area. It keeps your other grading,
bloom, optics, external LUT and fade settings.

**Import grade and exposure** appears if you supply both `PostProcessing.json` and
`Default Post Processing_PostProcessing.json` under `F4SE/Plugins/FO4CommunityShaders/PostProcessing`
before opening the menu. The import uses the supplied exterior and interior limits and 100%
histogram strength. The plugin ships without these optional files.

Turn off **Custom tone mapping** to grade Fallout 4's filmic output. This still uses the `use_gt7`
key so existing settings keep working. Leave Custom tone mapping on and turn off **Apply tone curve**
to grade without either curve. **Exposure (EV)** applies after metering. A value of `-1` halves
the light level.

- **Working space and white balance** controls the grade before tone mapping. Temperature uses hundreds of kelvin in TOML. For example, `exposureTemperatureTint = [1.0, 65.0, 0.0]` gives unity exposure, 6500 K and zero tint. Channel controls use RGB order.
- **OKLCH colour mixer** adjusts saturation, vibrance and hue globally. Each colour row adjusts hue, vibrance and brightness in that order.
- **External LUT** accepts DDS, PNG and BMP files. Enter a path relative to the Fallout 4 folder or an absolute path. Use a single horizontal row for luminance or per-channel curves, square slices laid out left to right along the blue axis for a strip, or a 3D DDS. Set the input range per channel. **LUT strength** mixes the external result with the base grade. Set `lut_strength` to 0 to keep the base grade or 1 for the full effect. Existing presets default to 1. Weather and time periods can blend strength while the file stays fixed. Select **Reload LUT** after replacing the file, or clear the path to remove it. If the file cannot load, the rest of the grade still applies.

**Custom bloom**, **Histogram auto exposure** and **Local exposure** start enabled when you load Post Processing.
Switch off **Local exposure** to keep your previous grade. For Fallout 4's eye adaptation alone, choose
**Game and histogram** and turn off both histogram and local exposure.

**Exposure mode** (`camera_exposure`) defaults to **Game and histogram** (0). **Auto ISO** (1) meters
between the minimum and maximum ISO values. **Manual ISO** (2) fixes the meter at the selected ISO.
Both camera modes use aperture, camera frame rate and shutter angle. At 24 fps and 180 degrees the
exposure time is 1/48 s, regardless of the game's frame rate. Doubling manual ISO adds one stop.
The readout shows the effective ISO, EV100 and exposure gain. Auto ISO reports when it reaches
either limit. An empty Auto ISO meter area uses the full frame. The shutter angle also controls motion blur when enabled. Local exposure and the final grade still apply.
Importing a grade or restoring Fallout 4 image space returns to mode 0.

- **Physical glare** starts off. It spreads light above the EV100 threshold through a lens or a pupil. The lens uses aperture blades and surface marks. The pupil adds eyelashes and an animated tear film. Lower **FFT resolution** to reduce memory use. The 1024 setting needs 96 MiB for the FFT textures, plus the full-resolution output. Set **Tear film strength** to zero to keep the pupil pattern static.
- **Grade per pixel** evaluates the same colour controls directly. Leave it off to cache a 64³ LUT and use **Curve preview** to inspect its response to greys from black to bright highlights.
- **Follow Fallout 4 camera** derives focal length from the world projection. The lens and depth of field share the sensor, aperture, blade shape and focus. The panel shows focal length, entrance pupil diameter and both angles of view. Lens glare accepts up to ten blades. Pupil glare stays independent.
- **Filmback** defaults to Custom to keep existing sensor widths. Full frame, Super 35 and APS-C use fixed dimensions. Horizontal gate fit uses the sensor width. Vertical fit uses the height and the output aspect ratio. **Set world FOV** asks the game for the angle of view of the chosen focal length. Leave it off for normal gameplay. If Fallout 4 or another mod changes the view, **Overridden** shows the requested and actual world angles. The camera follows the game until you change the requested angle.
- **Live image space** shows the current Fallout 4 values before grading. Check the base exposure, bloom, tint and focus alongside active fades, blur and depth of field modifiers. The panel is read-only.
- **Depth of field** accepts a distance from 0.01 to 10,000 metres, a screen position or a target. **Focus on target** follows the speaker in dialogue or the console selection when enabled. With the linked camera, losing the target holds the last focus point until a cut or reset. Independent target focus stops blurring when no target is available. LooksMenu temporarily focuses on the actor being edited. The linked lens follows the game projection. Independent depth of field uses an 18 mm lens in this menu. The lens uses the last completed GPU sample, so a focus pull can reach it a few frames later. The normal and bokeh overrides require a successful blur in the same frame. At the waterline, Fallout 4 draws the ordinary and fogged composites on opposite sides of its stencil mask. With custom focus active, both skip the second blur. The submerged side still applies depth fog. Distant blur stays native.
- **Aperture shape** uses procedural blades by default. The linked camera always uses its own blades at f/0.7 to f/32. Unlink it to restore the saved mask. Choose one of the six shared textures or select **Custom image** and enter a PNG, BMP, DDS or TGA path. Use a single 2D image up to 4096 pixels per side. If the file cannot load, the blades take over. Switch shapes and back to retry after fixing the file.
- **Physical lens** traces three colour channels through one of six lens prescriptions. **Highlight threshold** selects light sources in stops above middle grey. **Ghost intensity** and **Lens diffraction** control internal reflections and starbursts independently. Turn both off to keep only lens image effects. Turn the physical lens off to release its resources. Use the separate **Camera** controls for artistic distortion, colour fringing, edge blur and film grain. Turning on both combines their effects. Borders can let closer objects through using the resolved scene depth.
- **Lens flare** adds up to eight ghosts and a halo. Set the colour, opacity and position of each ghost separately. **Fast** keeps the original Fallout 4 cost by default. Choose zero blur iterations for sharp ghosts or up to four for a softer result. **Quality** convolves highlights with a single aperture. **Ultra** can use a different aperture size for each ghost. Matching sizes share one convolution. Both modes follow the camera aperture when linked. At 1024, the FFT uses 24 MiB plus 8 MiB per distinct size. Lower the resolution to save memory.
- **Filter bright areas** limits flares to highlights. Switch it off to inspect the full scene through the flare. Turn off **Render ghosts and halo** to isolate the input, or **Blur Fast flares** to keep the iteration count while comparing sharp and blurred ghosts. The texture previews show the input, Fast blur, the last aperture convolution and the final ghosts and halo. Bloom, glare, depth of field and local exposure also have previews.
- **Night vision shift** in the histogram settings shifts sensitivity towards blue in low light.
- **Motion blur** starts off. Pick a blur length or turn on **Use camera shutter**. A 180-degree shutter matches Medium. Each sample pair costs two colour, depth and motion reads. Motion blur uses the resolved scene and skips frames with missing or mismatched inputs.
- **Bloom** uses the threshold to pick out bright areas. Increase the radius to spread the glow. Level 1 controls the finest detail and level 8 the broadest glow. The default uses six levels and fades the broader ones to keep light around its source. Set **Bloom intensity** to zero to remove either type of bloom. The game still generates its own texture.
- **Local exposure** adjusts the scene before adding bloom. Lower **Highlight contrast** to compress bright areas or **Shadow contrast** to lift dark areas. **Detail strength** at 1 preserves fine contrast. Raise **Soft base blend** to soften halos near bright edges. The blur kernel size is a percentage of screen width.
- **Middle grey bias** shifts the pivot in stops. The highlight and shadow thresholds protect tones near that pivot. **Strength** scales the local correction. Zero strength skips the local passes. With histogram metering off, **Manual exposure** still sets the global multiplier. It defaults to 0.7. Switch off **Local exposure** as well to restore game metering.
- **Auto exposure** meters the centre 60% of the image on each axis by default. Setting either meter dimension to zero disables the histogram. By default it discards the darkest and brightest 10% of the sampled light values. Compensation shifts the result in stops. Adaptation speed controls how quickly the image responds to light changes.
- **Meter limits** default to `[-3.0, 0.0]` EV100 outdoors and `[-4.0, 0.0]` indoors. Set `AdaptationRange` and `InteriorAdaptationRange` independently.
- **Use outdoor image space** (`TimeOfDayExposure = true`) uses Fallout 4's current middle grey and exposure limits. Weather transitions and image-space modifiers follow the game. Missing or invalid limits fall back to the fixed exterior range. Interiors always use their own range. The switch starts off to preserve existing fixed limits.
- **Histogram strength** mixes exposure in stops. The default gives the histogram 35% of the result and Fallout 4 the other 65%. Set `histogram_strength = 1.0` for the original histogram-only response. Zero skips histogram metering and its compensation. With Local exposure enabled, this selects manual exposure.
- Addictol's High Res Bloom changes the resolution of the game's own bloom. Custom bloom reads the scene directly, so `nBloomScale` only affects the fallback image and the cost of producing the game texture.

### HDR Display

**Native HDR curves** uses the HDR Display paper white and peak in nits. GT7 uses the original HDR curve on an HDR display. The peak setting controls the tone curve. Fallout 4 applies its own colour lookup table later, so individual highlights can exceed that setting. SDR keeps the Fallout 4 calibration. **AutoHDR** expands SDR curves and the game filmic output before the final fade. Turn off Native HDR curves to use the SDR grade with AutoHDR, or turn off both to keep SDR levels. The Pip-Boy mask and interface bypass this expansion.

### Scene overrides

Open **Post Processing → Scene overrides** to edit a single setting. Pick a scene, a period and a setting. **Save scene value** stores the override in `PostProcessing/Editor.toml`. **Remove scene value** reveals the next applicable setting. Use **Refresh current location** after moving to another cell. The selection stays fixed while you edit. **Browse** lists current and saved scenes or the forms available to Fallout 4 in each category. Filter by editor ID, local form ID or plugin. For a weather, choose **All day** or a specific period. Only numeric values can blend between periods or weathers. **Custom entry time** sets the blend time in seconds for an all-day location override.

**Pause this setting here** skips that field at this scene and period, including matching entries from lower-priority files. The editor keeps the saved value. Resume it to use it again. Other layers still apply. For example, pausing a cell's saturation can reveal a weather override.

Choose **Copy saved settings from this scene**, then select a destination and period. For several scenes, use **Add destination** for each one or **Add all six periods for this scene**. Check the list and the conflict count before choosing **Paste into listed destinations**. The editor saves the whole list in one write. Clear the list to paste into just the current scene. Both paste options skip incompatible fields and keep existing entries unless you tick **Replace conflicting settings**. It copies values and pauses from the selected section of `Editor.toml`. Entry times only transfer between all-day location rules.

The editor starts each new value from your base settings. An asterisk marks entries already saved in the editor. Unsaved edits are discarded when you switch entry or refresh. The editor checks the new value against its permitted range and refuses to overwrite settings changed externally. Its entries take precedence over `Scenes.toml` for the same scene, period and setting.

In CS Editor, choose the weather layer and Post Processing. Enable an entry and set the values you want to change. Clearing a value reveals the underlying grade. The editor applies these values after the weather files and before location settings. The editor saves these entries under `[features.PostProcessing.weather]` in the main configuration. It applies them to each weather before blending from the previous weather to the current one.

For time, location or weather presets, create `F4SE/Plugins/FO4CommunityShaders/PostProcessing/Scenes.toml` in your mod and choose **Reload scene files**. Use the same keys and value types as the feature settings. A failed reload keeps the previous settings and logs the error. At startup, the editor's weather profiles still work if a scene file is invalid.

Mods can supply separate TOML files under `PostProcessing/Scenes/`. Files load in filename order. The first file to set a value for a particular scene and period wins. Your own `Scenes.toml` takes priority over those files for the same entry. Only `Scenes.toml` sets global transition options. CS Editor takes priority over file settings for its weather. Image spaces and locations can still override that result.

```toml
periodTransitionHours = 1.0
transitionEase = 1.0
locationTransitionSeconds = 5.0

[interior]
exposure_ev = -0.25

[time.Night]
exposure_ev = 0.5

[weather."0x2b52a~fallout4.esm".Day]
exposure_ev = 0.25
```

Outdoors, time applies first and weather overrides it. Interiors use the interior table instead. The six periods are Dawn, Sunrise, Day, Sunset, Dusk and Night. Weather and period entries support floats and float arrays. Use the local FormID without leading zeroes, followed by `~` and the plugin filename.

The active base image space (`image`), exterior worldspace (`world`), location keywords (`type`), exterior region (`region`), parent and child locations (`location`) and cell (`cell`) apply in that order. They use the same ID format as weather. Only LocType keywords from the innermost location apply, in form key order. Use the player’s current location when available, then the cell’s location. The current sky region takes precedence over the first region listed on the cell. Use **Preview base grade without scene overrides** to check the underlying grade without changing any files. A later table wins for each setting it specifies. Add `entryTransitions = { exposure_ev = 2.0 }` alongside a location's exposure value to blend that setting over two seconds when crossing an exterior cell or region boundary within the same worldspace. Interiors and changes of worldspace take effect immediately. Switches change immediately. Removing a layer reveals the settings below it. The menu edits the base settings, so a scene override can hide an edit until you leave that scene.

### Compatibility

When both features are installed and ready, Post Processing takes priority over Effects11.
Switch Post Processing off to use an active Effects11 preset. Switch both off for the regular
Community Shaders blend. Disabling image-space shader ownership returns the draw to Fallout 4.

Settings apply live. Restart the game after replacing the internal grading or optics shaders.
The shader reloader tracks the engine replacements separately.

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | The composite consumes the post-processing pipeline's scene and bloom | The cinematic draw reads the linear scene and Pip-Boy mask. The game supplies the tint input and the fallback bloom and exposure | Fallout 4 reuses the result for refraction before its gamma LUT. The normal and fade draws use different constant layouts. |
| Forced | Local Exposure supplies the Composite pass with log luminance, a bilateral grid and a blurred base | Use the shared compute shader and the same contrast and base calculations in both cinematic draws. Bind the textures at t99 to t101 and constants at b8. Use the current global exposure for the pivot | The game owns the low texture slots and b2. The scene and bloom already meet at this draw. The Pip-Boy mask still bypasses grading. |
| Divergence | The log luminance pyramid reserves up to ten mip levels | Allocate separate R16F textures through the last sampled level, at most mip 5. Keep the 64-pixel tiles and 32 slices of the RG32F grid | The host compute passes use individual texture views. Unused levels never contribute to the blur. |
| Forced | Motion blur reads motion from the active render region | Use resolved motion and convert first-person depth to world projection at the cinematic draw | Fallout 4 upscales both in place before image space. Applying the earlier resolution ratio would sample the top left twice. |
| Divergence | Bloom uses a separate composite | Draw the threshold, downsample and weighted upsample passes as pixel shaders into separate render targets. Apply the last weight before filtering that level and combine bloom in the cinematic draw | The draw restores the game’s render targets and skips levels beyond the last non-zero weight. |
| Divergence | Histogram metering feeds the camera stack | Meter the cinematic scene with the shared histogram and average passes. Choose the interior or exterior range, or read the blended exterior parameters from the game's cinematic draw. Mix exposure in stops | A fixed exposure cut that protects sunlit pavement also hides shadow detail in shops. The game supplies a different exposure for each image space. Local exposure and the Purkinje shift are separate effects. |
| Divergence | Bloom starts at 0 EV100 with a radius of 5 and seven equally weighted levels | Start at -1 EV100, radius 3 and mix 0.009. Taper levels 3 to 6 and leave 7 and 8 off | Pick up dim lamps without spreading the glow of a bright sky across shaded surfaces. |
| Divergence | Colour grading can rebuild a 64³ log LUT when controls change | Rebuild the 64³ LUT when the grade changes. Keep scalar contrast before lookup and saturation and gamma afterwards. The default GT7 path skips neutral log and Oklab conversions | Fallout 4's filmic curve maps 18% grey to 0.128 at the standard toe of 0.02. Scale linear BT.709 by 0.77 / (1 + 0.45 Y) before converting to GT7 units. This matches the shadow slope and middle grey, so use a linear GT7 toe to avoid darkening shadows twice. After GT7, ease the top 20% of the available chroma towards the BT.709 gamut boundary to preserve colour gradients in bright skies. |
| Divergence | The camera can drive vignette and the game tint starts at zero | Use the captured world projection or manual focal length, with anamorphic squeeze at the output aspect ratio. Game tint starts at full strength | Fallout 4 resolves upscaling before this draw. Keeping its tint preserves weather and image-space modifiers. The Pip-Boy bypass and final fade stay intact. |
| Forced | The external LUT runs in a separate raster pass | Sample the external LUT in the cinematic draw after the game tint and before the fade | Fallout 4 needs the final fade and Pip-Boy mask to bypass the LUT. |
| Divergence | OpenDRT has its own switch and a nested settings object | Select OpenDRT in the curve list. The flat TOML schema stores its parameters in nine rows of eight values in shader order | Settings and presets in the Fallout 4 host use scalar fields and fixed-size arrays. |
| Forced | The camera and border follow colour grading | Grade to an FP16 target when the camera is on. The cinematic draw restores Pip-Boy pixels and applies borders and the game fade | Preserve the game's refraction input and avoid fading twice. |
| Forced | The HDR output pass can expand an SDR grade | Expand the graded world with the shared AutoHDR curve before the game fade. Keep the PSF, blur and lens passes in the scene or camera stack | FO4 composites its interface before final HDR presentation. Expanding the final buffer would affect the interface. |
| Divergence | Cinematic Camera writes the world FOV | Follow the unjittered projection by default. Optional world FOV control converts the requested filmback angle to Fallout 4 camera units | Preserve first-person projection and external zoom. Limit the ray table to the scaled image circle to keep wide views inside the prescription. |
| Forced | Camera target tracking and physical lens | Use Fallout 4 dialogue, character customisation and console references. Feed the shared focus texture to DoF and read it asynchronously for the CPU lens model | Skyrim target lock relies on a separate Skyrim plugin. The FO4 lens reads resolved scene colour and canonical depth. |
| Divergence | CS Editor scene settings and preset layers | CS Editor weather profiles, an editor for loaded forms and time periods, individual TOML files per mod and a base grade preview | Fallout 4 stores weather entries in the scene editor. The scene files use FO4 form keys and the game supplies image-space blending. |
| Forced | Native HDR tone mapping and presentation | Convert the graded BT.2020 result back to linear BT.709 for the game composite. HDR Display handles the final HDR10 transform | Fallout 4 adds the interface before presentation. Applying PQ in the cinematic pass would encode it twice. |
