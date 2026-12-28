# Dynamic Cubemaps

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Authored 1x1 sentinel envmaps, Creator export and the Reflectance target select dynamic-reflection materials | Selection uses all surface water; native envmap materials keep their authored cube, and the live cube reaches materials through [Vanilla PBR](VanillaPBR.md) and [TruePBR](TruePBR.md) | Native cube-array registration rejects widths below 128 and the G-buffer has no reflectance/F0 channel |
| Forced | Capture before the deferred composite | Capture runs after the Forward cloud group | FO4 draws the sky after the composite |
| Forced | Capture the main color target | Geometry rebuilt as `3 * albedo * (diffuse A + diffuse B) + emissive`, plus the specular targets on Marschner hair, which hold its direct light; sky from scene color | FO4 has no diffuse-only target |
| Forced | Sky depth reconstructs a finite far-plane position | Sky depth 1.0 is placed on the far-plane direction | FO4's world projection has an infinite far plane |
| Forced | Single world projection | Native world depth partition decoded; first-person pixels excluded | First person occupies the near partition |
| Forced | Inference reads the engine reflection cube, rendered every frame | The host renders the sky into the engine cube (one polar and at most one side face per frame, sky root, previous camera origin). IBL is a second consumer | Vanilla FO4 never writes the engine cube |
| Divergence | Engine cube holds LOD land, objects and trees plus the sky on every face, refreshed every frame | LOD is drawn on the side and down faces, refreshed a face at a time; the up face is sky only (`engine_cube_lod`, default on). Sky only on every face while raytracing runs | FO4 object LOD is too costly to redraw on every face each frame |
| Forced | LOD land and objects drawn with their forward Lighting shaders | LOD draws with the base forward Lighting technique, an approximation of Skyrim's LOD shading | FO4 ships no forward Lighting permutation for LOD bases, and cube mode 21 draws nothing for FO4 LOD |
| Forced | Water blends the dynamic cube with the engine cube `CubeMapTex` by distance | Same blend; without a valid dynamic or engine cube water keeps its stock sky-gradient reflection | Permutations and sessions can lack a cube |
| Divergence | Consumers read only the GGX-prefiltered cubes | Each stream also publishes its unfiltered box-mip inference chain for [Vanilla PBR](VanillaPBR.md) | FO4's envmap formula picks a mip from gloss and needs a sharp cube; GGX prefiltering erases the detail |
| Divergence | `CreateCubemapRenderTarget_Reflections` and `CreateDepthStencil_Reflections` shrink the engine cube and its depth to 256 | `engine_cube_size` (default 1024) sizes the rendered cube and grows depth 7 to match; consumers read it box-filtered to 256 | FO4 object-LOD trees are sub-texel at 256 and scramble between redraws |
| Divergence | Both published cubes are encoded to BC6H at every publish, and t30/t31 bind the BC6H copies | t30/t31 bind the uncompressed R11G11B10 published cubes; nothing is encoded | Water is FO4's only t30/t31 reader and samples mip 0 only; upstream's forward Lighting and ViewAtmosphere readers do not exist in FO4 |
| Divergence | Water reflection weight is fresnel with the authored F0 | F0 is scaled by FO4's reflection amount (`VarAmounts.y`); weight is fresnel alone | FO4 F0 is about 4x Skyrim's; unscaled it mirrors the sky on near water |
| Divergence | Loaded DC defines `ENABLESSR` for water | Live `enabled_ssr` gates all SSLR while DC is enabled | Avoids recompilation; SSLR feeds surfaces and water |
| Divergence | SSLR confidence is linear | FO4 squares it; linear while DC is enabled | Stock bytes stay identical without DC |
| Forced | Any water with the dynamic cube also takes SSR | Water whose record or mesh turns screen reflections off takes the cube alone | FO4 neither traces nor binds the SSR targets for that water; 2 of about 1,090 base-game water uses |
| Forced | Water SSR hits add the previous frame's alpha-only target, reprojected, times `fAlphaWeight` | Not added | FO4 effect shaders write no separate alpha-only target |
| Divergence | `ApplyReflections` is disabled, so SSR reaches water only | Puddles take the water march; other deferred surfaces keep native SSLR and its Hi-Z tracer | Upstream applies no reflections to deferred surfaces, so no surface slice remains to port |
| N/A | Forward `Lighting.hlsl` sentinel path | | FO4 world and first-person emit no forward BSLighting passes |
| Pending | Authored per-material selection and complex material reflectance | Needs an FO4 reflectance/selection contract and authored assets | |
| Pending | Material authoring/export workflow replacing the Creator sentinel DDS export | Needs the selection contract first; 1x1 sentinel cubes cannot select native deferred materials | |
