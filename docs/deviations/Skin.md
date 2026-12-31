# Advanced Skin

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Detail and water normals are separate | They share one normal; rain beads and droplets bend it at 15%, as on other skinned meshes | The FO4 G-buffer holds one normal |
| Divergence | Primary roughness subtracts the specular map | It subtracts the gloss map measured from 0.3 | FO4 skin has a gloss map 15 times brighter than Skyrim's skin map, so the plain formula would double the shine |
| Divergence | Every light gives a highlight | Lights without FO4's specular flag give diffuse only | FO4 authors which lights shine |
| Divergence | Skin takes Skyrim's wet look without Wetness Effects | Without Wetness Effects, rain only darkens skin and raises its gloss | The skin lobes replace the native lobe that rain drives |
| Divergence | A wet creature is wet all over | Super mutant and second generation synth faces take the lower wetness of cloth | Their bodies have no skin flag, so a full film on the face alone would end at the neck |
| Divergence | Sweat follows stamina | Sweat follows action points; an actor without any does not sweat | FO4 has no stamina |
| Divergence | An actor's water height falls back to a search of nearby water objects | The engine's own water height for the actor is used alone | FO4 tracks the water around each reference |
| Divergence | An actor out of view keeps its wetness until it is drawn again | It keeps drying | Baked draws have no per-draw update, so all rows update once per frame |
| Divergence | Stubble and brows sit on skin that uses the model | Pixels under blended hair keep native light | Blended hair overwrites the material class |
| N/A | Horizon term on the skin reflection | | The G-buffer holds one normal |
| N/A | Specular fades with the material LOD | | The deferred lights have no material LOD value |
| N/A | Feral ghouls and first generation synths use the model when their material is skin | | FO4 does not give them the skin class |
| N/A | Channel packer for skin maps (TextureTools) | | External texture tools do the same work |
| Pending | Forward blended skin uses the model | Fading actors keep native light | `Lighting.hlsl` is a separate forward path |
| Pending | Material files per skin texture, with roughness, fuzz, AO, specular, detail and wetness maps | One set of values for all skin, with upstream's shipped detail normal | FO4 has no material key for composited faces yet |
| Pending | Material layers per character | One set of values for all characters | They build on the material files above |
| Pending | Light transmission through thin skin | Not available | It needs a thickness map, which vanilla FO4 lacks |
| Pending | Skin editor page | The settings page only | It edits the material files above |
