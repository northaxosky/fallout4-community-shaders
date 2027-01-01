# Light Limit Fix

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | LIGH DATA bits 14/15 and falloff/FOV authoring | External `Lights\*.toml` keyed by plugin-local LIGH/reference IDs | Bits 14/15 are used by TESForm (temporary/visible-distant); no free bits exist |
| Forced | Runtime memory overlay, `ProcessLight` radius before clustering, light lifetime | Radius is enlarged before native culling and restored on removal; t8 metadata follows the t6 append index | FO4 clusters lights for forward consumers; the native tiled list stays authoritative for deferred lighting |
| Forced | Clustered and strict `Lighting.hlsl` light consumers | Native raster (shadow/spot/gobo/attenuation-only) and tiled families call LLF; unflagged lights keep native attenuation and color | Deferred light passes |
| Divergence | Effect lights scaled by 0.5 and `PointLight` pi under Linear Lighting | Effect lights keep FO4's native effect point lane (no 0.5, no pi), with the t34 spot cone term; a local-shadowed spot drops the cone, as its shadow carries the falloff | Both factors are Skyrim calibrations |
| Divergence | Water clustered lights are 3x Skyrim's native water specular lane | FO4's native water specular lane, fragment-to-light, replacing it in world draws | The 3x is a Skyrim calibration |
| Forced | Spot lights not represented | Spot cones travel in an FO4 sidecar buffer at t34 beside the upstream light record | Skyrim has no spot lights |
| Forced | Persistent local shadow cache copied from the engine's shadow atlas | Each light's map is resampled into its cache slice right after the engine renders it; a light is shadowed once its map was cached in an earlier frame | FO4 reuses one shadow depth array for every light inside a frame, and its maps are corner viewports of that array |
| Forced | Local shadow matrix is the engine light transform | Spot clip matrix is rescaled to span its cache slice; hemisphere and omni matrices are used as published | The engine bakes the map's viewport scale and offset into the spot matrix |
| Divergence | Local shadow cache resolution defaults to the engine shadow map size | Defaults to 1024; no engine option | FO4 maps are distance-scaled corners of one 4096 slice |
| Divergence | Local shadow fades only by its fade-in | Also fades to zero toward the local shadow distance, like FO4's deferred shadow term | Native shadow-casting lights vanish at that distance |
| Divergence | Effects and water behind a hemisphere local shadow stay lit | Dark | FO4's deferred HALFOMNI shadow term darkens that half |
| Forced | Room index from the owning node's ancestors | Room is the owning fade node's direct parent | Engine association rule |
| N/A | Particle lights | | FO4 has no particle lights |
| Pending | Effects11 point-light color override | Not applied | Effects11 light controls not ported |
| N/A | ACEScg and color-mode cache key | | FO4 has no color management |
| N/A | Local shadow scheduler | | FO4 has no shadow-caster cap |
| N/A | Surface clustered shading | | Opaque lighting is native tiled |
| N/A | Light Limit and Strict Lights Count visualizations | | They visualize surface clustered shading |
| N/A | Shadow Mask visualization | | No FO4 shadow mask |
| Forced | CPU-decoded light color, `BRDFScale` 1/pi after `PointLight` | Applied to inverse-square radiance; unflagged color decodes with signed power 2.2 in deferred and forward consumers; negative lights are kept and subtract | Native local BRDF has no 1/pi and light color is `pow(diffuse, 2.2)` |
| Forced | 256-entry cluster list | Native 127-index tile appends are guarded so enlarged radii cannot spill into adjacent tiles | Native tile list size |
| Forced | `BSLight_GetLuminance` | Same attenuation on mean preconversion diffuse x dimmer x 4; render-only `currentFade` excluded | |
| Divergence | Lights are inverse-square only when authored | `derive_unauthored_lights` (default off, restart) fits `inverse_square`, `size` and an intensity scale per instance to the native falloff and radius; native radius kept; a TOML entry that sets the falloff is authoritative | Gives every light inverse-square falloff without authoring |
| Divergence | Authored radius recomputed from the animated dimmer | Derived lights keep the native radius and the dimmer scales only fade | `LIGH::Update` writes only the dimmer for flicker/pulse; recomputing reach would slide the fade window |
| Divergence | CS Editor light edits last for the session or go to a Light Placer entry | Edits save to `Lights\CSEditor.toml`, per placed light or per form, with undo and one Reset per light; the file loads last | FO4 has no Light Placer, and edits save at once, so Delete would equal Reset |
| Forced | Flag edits change the light form | The hook on the light update passes a copy of the form with the authored flags | Native forms are shared, and each cell updates only the lights whose form animates |
| Forced | Position edit moves the reference | An authored offset moves the light alone | Moving a reference writes it to the save |
| Pending | External emittance in the light editor | Not editable; an authored color replaces it | Not very useful right now; FO4 updates a region's color only while an object in the cell uses it |
| Divergence | The light editor picks a light by list | Also by a click on its marker in the CS Editor window | |
| Pending | Shadow type in the light editor | Not editable | Not very useful right now; it is fixed when the light is created |
| Pending | Slow Pulse, Dynamic and Portal Strict in the light editor | Not in the editor; `flags` in the TOML sets slow pulse | Not very useful right now; slow pulse looks the same as Pulse in FO4 |
| Pending | The light editor adds new lights to objects | Edits loaded lights only | Not very useful right now; it needs a counterpart to Light Placer |
| N/A | Light Placer override API | | FO4 has no Light Placer |
