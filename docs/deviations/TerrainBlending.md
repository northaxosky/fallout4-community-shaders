# Terrain Blending

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Objects sample the ground through terrain virtual textures (`EM_TERRAIN_VT_OBJECTS`) | The land draws again over the object pixels beside it, with its own mesh data and textures | FO4 has no terrain virtual texture |
| Forced | Every output blends by alpha | Color, normal and F0 lerp; gloss, emission, class, reflection, AO and parallax shadow switch per pixel, with the blend as the odds; motion stays the object's | Deferred G-buffer channels carry data that must not be averaged |
| Divergence | The blended normal turns toward the ground's up-facing normal | The ground's normal map lies on the object's own face | The G-buffer lights one normal per pixel; a normal halfway between a wall and flat ground faces the sun and draws a pale band |
| Divergence | Every object takes the full 12-unit band | A face that ends 7 to 14 units above the ground takes a quarter of it | FO4 scatters loose bricks and rubble lower than the band, which would hide them whole |
| Divergence | A face within 8 degrees of the ground takes a quarter of the band | The band shrinks with the rise of the face over the ground below 0.2 per unit across, to nothing for a parallel face | A quarter band also covers pavement that lies low over the land; mounds cross the land at 3 to 18 degrees and need the wider blend |
| N/A | Blended terrain and object prepass depth replaces main and prepass-copy depth for consumers | Consumers read ordinary depth | Screen-space consumers run after the G-buffer pass, which writes true terrain depth |
| Forced | Meshes flagged `kNoTransparencyMultiSample` skip blending | FO4 has no such flag; meshes under 24 units in radius skip it instead | The band would cover a mesh lower than itself whole |
| Divergence | Every static cutout takes the ground | Cutout decals without vertex colors skip it | Stone chips (`TrashDecal01-05`) and road paint lie flat on the ground, inside the band, which hides them whole; the decal layers of mounds have vertex colors |
| Divergence | The land weighs its layers by height | The ground on objects uses the plain layer weights | Height weights cost 0.02 ms at 4K for no visible change |
| Divergence | The object's luminance relief shifts the edge by up to half a band | Only noise shifts the edge | The contact mask reads the G-buffer, which holds no local mean of the object's texture |
| Divergence | The blend has no distance fade | It fades out from 1,536 to 2,048 units | Each near land quad draws twice more, and the fade limits how many do |
| N/A | `bEnableLandFade` forced off | Nothing changed | FO4 land fade darkens albedo and has no alpha path |
