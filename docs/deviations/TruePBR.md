# TruePBR

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Mesh material data comes from a NIF shader type and per-NIF overrides | JSON BGSM: the vanilla keys plus a `TruePBR` object (`version`, `common`, `textures`, `features`, `parameters`) with upstream key names; absent keys take the vanilla values; the file must start with `{` | FO4 BGSMs override NIF shader data |
| Divergence | Feature switches are NIF shader flags; only `thinSurface`, `foliage` and `glintParameters.enabled` have JSON keys | All ten are booleans in `TruePBR.features` | One place for every switch |
| Divergence | Roughness, ambient occlusion and F0 are material inputs of the lighting pass | Carried through the deferred G-buffer: roughness and occlusion are 8-bit, F0 is 11/11/10-bit float | FO4 lights deferred |
| Divergence | Wet surfaces gain a water lobe | Native wetness smooths and darkens them | Wetness Effects is not ported |
| Divergence | Screen-space occlusion applies to the lit color | Without SSGI, native SSAO occludes only the ambient diffuse and the environment of a PBR pixel | Direct light and emission are not ambient |
| Divergence | Each pixel shades one surface | Terrain blend edges between PBR and non-PBR surfaces mix parameters, and the class follows 50% coverage | Deferred G-buffer |
| Divergence | Blended decals are lit per layer | Decals blend into the G-buffer: color, emission, F0 and occlusion by coverage; normal, roughness and class stochastically, on PBR decals only | FO4 lights deferred |
| Divergence | No-specular and attenuation-only lights are separate permutations | Tiled lights map attenuation-only and no-specular flags as the raster families do | One tiled shader serves every light |
| N/A | Point-light parallax soft shadows on PBR surfaces | Not applied | See Extended Materials |
| Pending | Interlayer parallax of two-layer materials | Those records render flat | Needs the two-layer lobe |
| Pending | Terrain Variation heights and stochastic sampling on PBR meshes | PBR meshes march the plain height map | PBR pixels skip the mesh variation lane |
| Divergence | Texture sets take parameters from `PBRTextureSets\<EditorID>.json` and textures from their own slots | `Materials\PBRTextureSets\<EditorID>.bgsm`: a JSON BGSM whose `TruePBR` object names its textures; absent base color, normal and emissive come from the texture set | One loader for meshes and texture sets; replacers need no plugin |
| Divergence | Texture sets name no material | A texture set whose MNAM names a PBR BGSM takes that record; an editor-ID file for the same set wins | FO4 texture sets can name a BGSM |
| Divergence | Texture-set parameters are edited in the menu | Fixed for the session | Records are immutable |
| Divergence | Simple decals from a PBR texture set render with a PBR lighting material | Projected decals from a PBR texture set shade PBR in the deferred decal pass: color, F0 and occlusion blend by coverage; normal, roughness and class stochastically; multiplicative sets blend by alpha | FO4 projects world and impact decals into the G-buffer |
| Divergence | A decal over a PBR surface shades with its own material | A vanilla projected decal fades the surface's F0 and occlusion toward a dielectric by coverage | The vanilla decal writes no F0 |
| Pending | Emissive projected decals | Projected PBR decals render without emission | The decal pass writes no emission target |
| Divergence | One PBR layer puts all 4 quads of a cell on the PBR shader, with 6 tiles per quad | A quad shades PBR when one of its 4 bound layers is PBR; the other quads of the cell stay vanilla; layers past 4 are dropped as in vanilla | FO4's landscape setter binds 4 layers per quad |
| Divergence | A non-PBR tile in a PBR cell takes roughness from its normal alpha | A vanilla layer in a PBR quad takes roughness from its `_s` green, with metallic 0, occlusion 1 and F0 0 | FO4 stores landscape gloss in `_s` green |
| Divergence | A non-PBR tile in a PBR cell has height 0 | A vanilla layer in a PBR quad keeps its Extended Materials height from `_s` alpha | Its `_s` stays bound, so its relief continues across the quad edge |
| Divergence | Landscape displacement takes `displacementScale` at full depth and normalizes heights scaled above 1 | Half depth, as Extended Materials terrain; the product is limited to 1 | FO4 landscape spans twice Skyrim's world units per UV, and the shared marcher clips heights scaled above 1 |
| Pending | Emissive skinned decals | Skinned PBR decals render without emission | The default lighting material binds no glow map |
| Pending | Vertex color interpolates encoded | Decoded per pixel from the linear value the vertex shader outputs | The vertex shader gamma-decodes before interpolation |
| Pending | Parallax on model-space-normal variants | PBR materials there render flat | Those variants compile without the marcher |
| Pending | Skin, face and hair materials | A material whose vanilla keys set skin tint, facegen or hair renders vanilla | Actor tint pipelines are separate |
