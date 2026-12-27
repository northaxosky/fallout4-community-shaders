# Effects11

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | The chain reads `kMAIN` and writes the tonemap output target | The chain works on a copy of the scene, and the replaced cinematic draw outputs its result | The game issues the cinematic draw itself and applies its fade there |
| Forced | Depth is always available | The canonical cinematic depth is requested only for techniques that read it; the game draws the frame when depth, camera, bloom or luminance is missing | FO4 depth for this pass is a copy that can be missing |
| Forced | Full-size textures match the screen | They match the scene texture | FO4 can render the scene below output resolution |
| Forced | `Params01` holds Skyrim image-space values | `Params01` holds FO4's rows; the fade row reads zero except where a preset compares it | FO4 presets expect the game's constants, and the game applies the fade after the chain |
| Forced | Effects11 reads the Skyrim frame interval | The shader timer, exposure and focus share Fallout 4's unscaled `BSTimer::realTimeDelta` | The interval between callbacks can include capture overhead or time spent with the feature inactive |
| Forced | The sky keeps the previous weather | A settled weather is its own previous one, and one cleared during a transition is kept from the last frame | FO4 clears the previous weather |
| Forced | Weather groups follow the weather | In a skyless interior the lighting template of the cell, and on AE of the room, selects the group | Such cells have no weather |
| Forced | Uncovered interior pixels are drawn by the game | A skyless interior background is cleared before deferred lighting | FO4 leaves them untouched, so the last preset frame would feed the next one |
| Forced | Weather IDs drop the load-order index | Light-plugin IDs keep their prefix and light index | Two light records could otherwise select the same weather |
| Forced | ImGui windows, right-click menus and Ctrl+S | Panels on the DearModdingUI page, with menu buttons and host hotkeys | DearModdingUI clients have no windows, context menus or key queries |
| Divergence | `UseOriginalPostProcessing` stops the chain | The preset's `ORIGINALPOSTPROCESS` technique draws in place of the selected one and the other stages run; a preset without it leaves the frame to the game | FO4 presets keep that technique for the switch |
| Divergence | No prepass | `enbeffectprepass.fx` runs before depth of field | FO4 presets ship it |
| Divergence | No equivalent | `UseOriginalBloom`, `UseOriginalAdaptation`, `UseOriginalColorFilter`, `DisableGameDepthOfField`, `EnableDithering`, `UsePaletteTexture` and `UseProceduralCorrection` are honored | FO4 presets set them |
| Divergence | Lens techniques are numbered from one | `TECHNIQUE=0` selects None for `enblens.fx` and keeps `EnableLens` independent | In Fallout 4, DECENT 1.5.1 produces no lens streak at zero and a blue streak at one |
| Divergence | Only `enbeffect.fx` and depth of field get bloom, lens and adaptation | Every later stage gets them | FO4 prepass and postpass files sample them |
| Divergence | A technique can target any common texture by name | Only `RenderTarget*` names are targets; other names draw to the regular output | FO4 presets put `TextureBloom` and `TextureLens` on ordinary color passes |
| Divergence | A helper technique ignores its `UIBinding` | A helper that is switched off does not draw, and adaptation holds its last value | FO4 presets hold their exposure this way |
| Divergence | Histories restart when a preset is applied | They also restart after a resize, a game reset or a skipped frame | Those frames describe another image |
| Divergence | FX shares the lighting weights and the relative distance to the day and night hours | FX keeps all periods indoors, splits interior light by the Day weight and uses one minus Night outside or one inside for `ENightDayFactor` | FO4 presets use separate values for lighting and the shader blend |
| Divergence | The last weather group listing an ID wins | The first group wins | ENB keeps the first |
| Divergence | Edits are written into the preset | Edits and overlays are saved under Documents and read over the preset | A preset's files stay as its author shipped them |
| Divergence | A missing or unreadable texture is logged | An unreadable texture, or one outside the preset, fails the effect; a missing one is reported | A preset that cannot draw correctly should say so |
| Divergence | An effect that throws while drawing is not handled | The game draws the frame until the preset is reloaded | The chain runs inside the game's own draw |
| Divergence | A preset that does not load leaves none running, and an error while it is read is not handled | A switch goes back to the preset that was running, if one was, and an error only leaves the chain off until a load succeeds | F4CS turns a feature off for the session when it throws |
| Divergence | Preset ini files are read key by key through the narrow Win32 functions | Each section is read once through the wide functions | A preset with 42 weather files took seconds to load, and some folder names could not be opened |
| Divergence | An edit reaches the weathers of its own group | It reaches every group that names the same file | The file holds one value for all of them |
| Divergence | A technique whose name ends in a number always follows the base name | One with its own `UIName` is a base itself | It can be selected, and drew nothing |
| Divergence | A commented-out `#pragma uidefine` or `exists` is read, and only `true` and `false` are bool words | Comments are ignored, and `yes`, `no`, `on`, `off` and any case are read as the editor reads them | The shader failed to compile or got another value than the editor showed |
| Divergence | The toggle hotkey changes the post-processing mode | It turns the preset's `UseEffect` around until it is pressed again or `UseEffect` changes, without changing or saving it | F4CS has no such mode |
| Pending | Sky, cloud, fog, ambient, point-light, sun, sprite, particle, fire and water controls, and volumetric rays | Shown in the editor and published in b6 `enbSettings`, not applied | Their consumers in FO4's lighting, sky and water shaders are not ported |
| Pending | All of `enbSettings` is published | The scattering color and dust tint, the billboard sizes with the sun disc terms, and the volumetric light scale and color read zero | The sun color grade is not ported, how FO4 keeps the billboard bounds is unknown, and it has no volumetric lighting |
| Divergence | `[RAIN]` keys use Real Rain | The editor controls FO4 exterior drops through the scene preset and effect shaders | Interior scenes suppress drops. Overlay locks and preset handoff still apply |
| Pending | Adapted luminance published to the engine | Not published | No typed FO4 target is known |
| Pending | Presets page, preset export and handing settings back to CS features | The feature page selects, rescans and reloads presets | FO4 has no unified preset catalog |
