# Grass Lighting

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Root visibility scales the light on each blade | Root visibility scales the blade's color and specular strength | FO4 lights grass in later screen passes, after the blade's height is gone |
| Forced | The grass vertex constants carry the mesh height | Each draw passes the mesh height to the pixel shader | FO4's grass constants have no free slot |
| Forced | Each plant takes light as one dome | A whole patch takes light as one dome | FO4 grass instances are patches up to 90 units wide |
| Forced | Each light reads the clump normal at full precision | The prepass stores it with 4 bits per axis, dithered | The light passes run later, and grass leaves one G-buffer byte free |
| N/A | `SubsurfaceScatteringAmount` and `SubsurfaceBalance`, default 1.0, move half of a blade's front light to its back | No settings; the material sets the light from behind | FO4 grass materials author back light and subsurface rolloff, and [TruePBR](TruePBR.md) materials author subsurface; the defaults would halve the front light |
| N/A | `Glossiness`, `SpecularStrength`, `OverrideComplexGrassSettings`, `ComplexGrassThreshold` | No settings | They serve complex grass, which packs a normal map into the grass texture; FO4 grass has separate normal and specular maps |
| N/A | `MidLODBrightness`, `FarLODBrightness` | No settings | FO4 grass mods ship no LOD models |
| N/A | `PBRWrappedLightingAmount` setting, default 0.5 | Fixed at 0.5 | [TruePBR](TruePBR.md) owns FO4's physically based grass light |
