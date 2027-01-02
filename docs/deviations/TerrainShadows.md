# Terrain Shadows

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Skyrim native directional consumers | Directional terms of BSDFLight, BSWater, lit BSEffect and soft falloff BSEffect volumes; point and ambient terms stay separate | Deferred lighting |
| Forced | Lighting samples the interpolated world position | Distant land passes extra depth precision through the prepass Aux target to deferred sunlight and the shadow debug view | Reconstructing distant receivers from FO4's 24-bit depth alone moves shadows as the camera moves |
| Divergence | `EnableTerrainShadow` setting | No feature settings (framework `enabled` only) | |
| N/A | `ReplaceFarCascadeTerrain` setting | | FO4's loaded land casts no sun shadow |
| Forced | Child worldspace readiness checks its own editor ID | Checks the resolved inherited-land parent | Loading resolves inherited land to the parent |
| N/A | RunGrass shader family | Grass receives the multiplier through deferred directional BSDFLight routes | FO4 has no distinct RunGrass target |
| Pending | Particle and volumetric sunlight | Not ported | Native FO4 particles have no sunlight term to scale; volumetric receivers port with Physical Sky |
| Pending | Reflections and other secondary views | Stay stock | Need their own camera/depth publication |
| N/A | Distant tree forward receiver | Distant trees receive the multiplier through deferred directional BSDFLight routes | FO4 draws BSDistantTree in the deferred prepass |
