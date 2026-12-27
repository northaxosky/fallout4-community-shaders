# Interior Sun

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| N/A | `TES::GetWorldSpace` hooks turn the sun on in interiors with a CS cell flag | The native Sunlight Shadows and Use Sky Lighting cell flags gate the feature | FO4 renders sun cascades in those cells natively |
| N/A | Rooms and portals facing the sun join the directional shadow casters | Stock caster gathering | Previs queries static shadow casters along the sun direction |
| Forced | Cull mode set before each shadow pass in `RenderPassImmediately` | Immediate casters set it in `BSUtilityShader::SetupGeometry`; replayed techniques without skinning render with the no-cull raster states in place of the back-cull ones | Most FO4 casters replay command buffers with their cull mode baked in |
| Forced | Casters stay single-sided when skinned or `kAssumeShadowmask` | Casters stay single-sided when skinned | FO4 has no `kAssumeShadowmask` flag |
| Forced | `fInteriorShadowDistance` | The cached sun shadow distance is replaced while the player is in a sun interior | FO4 has no interior shadow distance setting |
| Forced | Sun interiors pass the light-value worldspace check | The player's light value treats sun interiors as exteriors, including the exterior light-level offset | FO4 gates the sun raycast on the exterior detection check |
| N/A | Volumetric Lighting turns on in sun interiors | | FO4 has no upstream Volumetric Lighting |
| Divergence | Mods set the sunlight cell flag | A per-interior `sunlight_shadows` override sets the native flags as the room loads | No vanilla FO4 interior has Sunlight Shadows |
| Divergence | Room light and lamps scale through Linear Lighting's `ambientMult` and `pointLightMult` | Same settings here, for sun interiors only; lights carried by actors keep their strength | Linear Lighting is N/A; FO4 lamps outshine the sun |
| Forced | Intensities multiply the light colors in the shared constant buffer | The engine's HDR sunlight scale, ambient transform and light dimmers are scaled | Stock and injected FO4 light passes read those values directly |
| Forced | Light multipliers change rendering only | `pointLightMult` also scales the lamp light that stealth detection reads | FO4 detection and rendering share the light dimmer |
| Pending | Volumetric intensities, Window Glow Multiplier, mapped windows and detected openings | Not ported | |
| Pending | Physical Sky's force-all-interiors setting enables the feature | | Physical Sky is not ported |
