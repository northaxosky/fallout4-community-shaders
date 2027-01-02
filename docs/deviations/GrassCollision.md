# Grass Collision

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Feature off leaves grass unbent | Feature off restores the engine's four-collider push | Skyrim grass has no stock collision; FO4 prepass grass pushes from four engine colliders, so the field replaces them instead of stacking |
| Forced | Collision spheres from hkp rigid-body shapes | Spheres from hknp shapes: radius from the local AABB (sphere half-width, otherwise the largest half-extent), center from the body's center of mass | FO4 uses Havok hknp, which has no box or cylinder shape type |
| Forced | Samples the field 95% of the way to the clump root, so each clump bends as one | Samples under each vertex, with the instance origin's height as ground | FO4 grass instances are patches up to 90 units wide, so clump sampling slid the whole patch when an actor touched its middle |
| Divergence | Grass snaps into a contact and recovers with a spring (`PressTime` 0, `smoothRecovery` false, rate 1.5) | Contacts ease in over 0.04 s; smooth recovery at rate 0.75, the values upstream's Procedural Grass draft passes | Snapped contacts jerked the blades; with per-vertex sampling the spring swung them past upright in under 0.2 s |
| Divergence | `EnableGrassCollision` setting | Framework `enabled` switch only | The host already draws an Enable switch for every feature |
| Divergence | A tile mask lets the cull skip the contact field for grass no actor touched | Every grass vertex near the camera samples the field | The picture is the same; the GPU time it would save is not measured |
| Divergence | Holds the grass wind settings (gusts, flutter, storm waves) | [Wind](Wind.md) holds them | Turning collision off keeps the gusts |
