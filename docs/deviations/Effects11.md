# Effects11

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | The chain reads `kMAIN` and writes the tonemap output target | The chain works on a copy of the scene, and the replaced cinematic draw outputs its result | The game issues the cinematic draw itself and applies its fade there |
| Forced | Depth is always available | The canonical cinematic depth is requested only for techniques that read it; the game draws the frame when depth, camera, bloom or luminance is missing | FO4 depth for this pass is a copy that can be missing |
| Forced | Full-size textures match the screen | They match the scene texture | FO4 can render the scene below output resolution |
| Forced | `Params01` holds Skyrim image-space values | `Params01` holds FO4's rows; the fade row reads zero except where a preset compares it | FO4 presets expect the game's constants, and the game applies the fade after the chain |
| Forced | The sky keeps the previous weather | A settled weather is its own previous one, and one cleared during a transition is kept from the last frame | FO4 clears the previous weather |
| Forced | Weather groups follow the weather | In a skyless interior the lighting template of the cell, and on AE of the room, selects the group | Such cells have no weather |
| Forced | Uncovered interior pixels are drawn by the game | A skyless interior background is cleared before deferred lighting | FO4 leaves them untouched, so the last preset frame would feed the next one |
| Forced | Weather IDs drop the load-order index | Light-plugin IDs keep their prefix and light index | Two light records could otherwise select the same weather |
| Forced | ImGui windows, right-click menus and Ctrl+S | Panels on the DearModdingUI page, with menu buttons and host hotkeys | DearModdingUI clients have no windows, context menus or key queries |
| Divergence | `UseOriginalPostProcessing` stops the chain | The preset's `ORIGINALPOSTPROCESS` technique draws in place of the selected one and the other stages run; a preset without it leaves the frame to the game | FO4 presets keep that technique for the switch |
| Divergence | No prepass | `enbeffectprepass.fx` runs before depth of field | FO4 presets ship it |
| Divergence | No equivalent | `UseOriginalBloom`, `UseOriginalAdaptation`, `UseOriginalColorFilter`, `DisableGameDepthOfField`, `EnableDithering`, `UsePaletteTexture` and `UseProceduralCorrection` are honored | FO4 presets set them |
| Divergence | Only `enbeffect.fx` and depth of field get bloom, lens and adaptation | Every later stage gets them | FO4 prepass and postpass files sample them |
| Divergence | A technique can target any common texture by name | Only `RenderTarget*` names are targets; other names draw to the regular output | FO4 presets put `TextureBloom` and `TextureLens` on ordinary color passes |
| Divergence | A helper technique ignores its `UIBinding` | A helper that is switched off does not draw, and adaptation holds its last value | FO4 presets hold their exposure this way |
| Divergence | Histories restart when a preset is applied | They also restart after a resize, a game reset or a skipped frame | Those frames describe another image |
| Divergence | The last weather group listing an ID wins | The first group wins | ENB keeps the first |
| Divergence | Edits are written into the preset | Edits and overlays are saved under Documents and read over the preset | A preset's files stay as its author shipped them |
| Divergence | A missing or unreadable texture is logged | An unreadable texture, or one outside the preset, fails the effect; a missing one is reported | A preset that cannot draw correctly should say so |
| Divergence | An effect that throws while drawing is not handled | The game draws the frame until the preset is reloaded | The chain runs inside the game's own draw |
| Pending | Sky, cloud, fog, ambient, point-light, sun, sprite, particle, fire and water controls, and volumetric rays | Shown in the editor, not applied | Their consumers in FO4's lighting, sky and water shaders are not ported |
| Pending | `[RAIN]` keys | Not usable | Real Rain is not ported |
| Pending | Adapted luminance published to the engine | Not published | No typed FO4 target is known |
| Pending | Presets page, preset export and handing settings back to CS features | The feature page selects, rescans and reloads presets | FO4 has no unified preset catalog |
