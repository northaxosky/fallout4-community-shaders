# Grass Lighting

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Root visibility scales the light on each blade | Root visibility scales the blade's color and specular strength | FO4 lights grass in later screen passes, after the blade's height is gone |
| Forced | The grass vertex constants carry the mesh height | Each draw passes the mesh height to the pixel shader | FO4's grass constants have no free slot |
| Forced | Each plant takes light as one dome | A whole patch takes light as one dome | FO4 grass instances are patches up to 90 units wide |
| Pending | `BasicGrassBrightness` scales grass color, default 1.0 | No setting | |
| Pending | `ClumpShading` also dims light by the clump's facing toward each light | It bends blade normals only | FO4's light passes have no clump normal |
| Pending | `SubsurfaceScatteringAmount` and `SubsurfaceBalance`, default 1.0, light a blade equally from the front and the back | The material's own back light and subsurface rolloff light it, much weaker than the front | FO4 grass materials already author back light |
| N/A | `Glossiness`, `SpecularStrength`, `OverrideComplexGrassSettings`, `ComplexGrassThreshold` | No settings | They serve complex grass, which packs a normal map into the grass texture; FO4 grass has separate normal and specular maps |
| N/A | `MidLODBrightness`, `FarLODBrightness` | No settings | FO4 grass mods ship no LOD models |
| N/A | `PBRWrappedLightingAmount` setting, default 0.5 | Fixed at 0.5 | [TruePBR](TruePBR.md) owns FO4's physically based grass light |
