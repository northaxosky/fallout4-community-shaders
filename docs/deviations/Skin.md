# Advanced Skin

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Detail and water normals are separate | They share one normal; rain beads and droplets bend it at 15%, as on other skinned meshes | The FO4 G-buffer holds one normal |
| Forced | A head's material file is named after the texture it shows | After the face texture set that the shown texture is made from | FO4 composites or bakes one face texture per character |
| Forced | Skin thickness comes from the game's `_sk` slot | From the material file's `thickness` texture, which Skyrim's reader rejects | FO4 has no such slot and no such vanilla texture |
| Divergence | Primary roughness subtracts the specular map | It subtracts the gloss map measured from 0.3 | FO4 skin has a gloss map 15 times brighter than Skyrim's skin map, so the plain formula would double the shine |
| Divergence | Every light gives a highlight | Lights without FO4's specular flag give diffuse only | FO4 authors which lights shine |
| Divergence | Skin takes Skyrim's wet look without Wetness Effects | Without Wetness Effects, rain only darkens skin and raises its gloss | The skin lobes replace the native lobe that rain drives |
| Divergence | A wet creature is wet all over | Super mutant and second generation synth faces take the lower wetness of cloth | Their bodies have no skin flag, so a full film on the face alone would end at the neck |
| Divergence | Sweat follows stamina | Sweat follows action points; an actor without any does not sweat | FO4 has no stamina |
| Divergence | An actor's water height falls back to a search of nearby water objects | The engine's own water height for the actor is used alone | FO4 tracks the water around each reference |
| Divergence | An actor out of view keeps its wetness until it is drawn again | It keeps drying | Baked draws have no per-draw update, so all rows update once per frame |
| Divergence | Stubble and brows sit on skin that uses the model | Pixels under blended hair keep native light | Blended hair overwrites the material class |
| Divergence | A material file validates `authoredFor` against its texture | The member is kept and not checked | It only warns the author in upstream's editor |
| Divergence | A character file needs its plugin installed | It needs the NPC record too | A mistyped form ID is reported instead of doing nothing |
| Divergence | Skin draws are recorded as any other | They stay out of baked command buffers | A material file can load or change after the draw is baked |
| N/A | Horizon term on the skin reflection | | The G-buffer holds one normal |
| N/A | Specular fades with the material LOD | | The deferred lights have no material LOD value |
| N/A | Feral ghouls and first generation synths use the model when their material is skin | | FO4 does not give them the skin class |
| N/A | Material files in path tracing | | Path tracing uses the common settings for all skin |
| N/A | Channel packer for skin maps (TextureTools) | | External texture tools do the same work |
| Pending | Forward blended skin uses the model | Fading actors keep native light | `Lighting.hlsl` is a separate forward path |
| Divergence | The editor keeps a draft until it is saved | Each change saves when the control is released, with undo | The CS Editor's other pages work this way |
| Divergence | The editor lists the diffuse and the normal texture of each skin shape | It lists the one whose material the shape uses | The other one's values do nothing |
| Divergence | The editor picks the player or the console's selection | It lists the people whose skin is on screen, and a click in the game picks one | The CS Editor window has clicks in the game |
| Pending | The editor previews a fixed wetness on the edited skin | Not available; the debug overrides of Wetness Effects wet the whole scene | They do nearly the same work |
| Pending | The editor warns when a skin texture changed after its material was made | Not available | It only warns, and it reads the whole texture to compare |
| Pending | The editor imports and exports character files | Not available; the file can be copied by hand, and Copy values from takes another person's numbers | One small text file holds one character |
| Pending | The editor can write into a chosen mod folder | It writes into `Data`, which a mod manager redirects, such as to Overwrite in Mod Organizer | The game may not see files added to a mod folder until it restarts |
