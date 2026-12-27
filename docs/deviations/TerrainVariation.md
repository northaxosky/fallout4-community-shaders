# Terrain Variation

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Consumers in `Lighting.hlsl` | Consumers live in the `DFPrepass` pixel stage: near terrain and landscape-textured meshes (decals and object LOD excluded) | FO4's world frame is deferred |
| Forced | `ComputeStochasticOffsets` takes world xy | Fed world xy times 0.5 | An FO4 landscape tile spans 341.33 units, twice Skyrim's |
| Forced | Six landscape layers; spec/gloss in the normal alpha | Four layers with a separate per-layer material map sampled with the same offsets | FO4 landscape material layout |
| Forced | Per-draw mesh-variation bit in the feature descriptor | Host classifies each prepass draw; the shader applies `enableMeshSupport` live | The prepass has no feature descriptor |
| Divergence | Mesh eligibility: a land texture's diffuse path, or its file name under a `landscape/` directory | Also any texture under `landscape/` `rocks`, `dlc06rocks`, `ground`, `trees` or `dirtcliffs`; roads, pier, grass, plants, glowingseaash, rrtracks, sinkhole, `stonewall*` and `rockriverstones*` excluded | FO4 rock, cliff and tree meshes use their own textures, not land texture diffuses; excluded sets tile poorly |
| Forced | Variation on instanced terrain | Not applied | The engine never binds it |
| Pending | Stochastic RMAOS for `TRUE_PBR` landscape and meshes | No TruePBR consumer yet | |
