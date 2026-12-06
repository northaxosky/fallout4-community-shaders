# Image Based Lighting

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Consumers `#undef` `IBL` without `DYNAMIC_CUBEMAPS` | `Load` fails unless Dynamic Cubemaps is loaded | Effect and DistantTree are not DC targets |
| Forced | Sky SH from the reflections cube, rendered every frame | Host `SkyReflectionCube` ([Dynamic Cubemaps](DynamicCubemaps.md)), rendered only while IBL asks; a stale or interior cube clears the sky SH to zero | Vanilla FO4 never writes the engine cube |
| Forced | Lighting replaces `directionalAmbientColor`, then Skylighting scales it | Replaces the vanilla diffuse ambient in DFLight and the tiled pass before the Skylighting scale; reflection-direction ambient keeps only the Skylighting scale | Deferred ambient is a separate linear DALC addend |
| Forced | SSGI recompose uses `Masks.z` luminance | Luminance from a replay of the lighting ambient (ambient times albedo) | FO4 has no `Masks.z` |
| Divergence | Specular IBL in `DeferredCompositeCS`: `reflectance * (envSpecular + skySpecular)` | Not applied to deferred surfaces: native envmap sites keep FO4's formula with the authored cube or [Vanilla PBR](VanillaPBR.md)'s live cube; `ReflectionNormalisationScale` is unused | Vanilla PBR owns deferred envmap reflections |
| Forced | Fog tint in Lighting, Water, ISSAOComposite | Tints the vanilla fog color at the DFComposite fog families, Water, Effect and DistantTree, ahead of the sun and grey blends; Effect and DistantTree also get the composite's sun blend, Water has its own | FO4 adds sun and grey blends per pixel, and forward fog has none |
| Forced | Distant tree ambient from `GetAmbient(normal)` | Position rebuilt from depth; normal is `-cross(ddx, ddy)`; without IBL the stock flat ambient stays. Distant-tree DALC is not ported | The forward stage has no world position |
| Divergence | Effect lighting runs for every lit effect | IBL alone leaves effects stock apart from the fog tint | Effect lighting is gated separately |
| N/A | `DisableInWorldMap`, `isMapMenuOpen` | | FO4 has no 3D world-map scene |
| N/A | `UseStaticIBL`, `DiffuseIBL.dds`, `SpecIBL.dds` | | Out-of-world draws receive no ambient term in FO4 |
| N/A | Water ambient and underwater refraction fog tint | | FO4 water ambient is a sun lobe, not DALC |
| N/A | `Lighting.hlsl`, `Particle.hlsl`, `RunGrass.hlsl`, `ISSAOComposite.hlsl` consumers | Composite fog families and DFLight ambient cover them | FO4 world and first-person emit no forward BSLighting, and BSParticleShader never draws; secondary-view BSLighting stays stock |
| Pending | `EFFECTS11` blocks (`GetDiffuseIBL` sky tilt, volumetric rays IBL) | Effects11 integration | |
| Forced | Distance fallback off in interiors | Also off while the host sky cube is unavailable | The sky SH is zero then, so the fallback would fade distant ambient and fog to black |
