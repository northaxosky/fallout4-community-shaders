# Terrain Shadows

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Skyrim native directional consumers | Directional terms of BSDFLight, BSWater, lit BSEffect and soft falloff BSEffect volumes; point and ambient terms stay separate | Deferred lighting |
| Divergence | `EnableTerrainShadow` setting | No feature settings (framework `enabled` only) | |
| N/A | `ReplaceFarCascadeTerrain` setting | | FO4's loaded land casts no sun shadow |
| Forced | Child worldspace readiness checks its own editor ID | Checks the resolved inherited-land parent | Loading resolves inherited land to the parent |
| N/A | RunGrass shader family | Grass receives the multiplier through deferred directional BSDFLight routes | FO4 has no distinct RunGrass target |
| Pending | GameHour console/Papyrus hooks, fast-travel event | Wait/sleep/load/interior-exit request a full refresh and hour-jump polling covers large changes; small forward-hour edits need host hooks. A refresh waits for Sky Sync's completed transition when it runs | |
| Pending | Particle and volumetric sunlight | Not ported | Native FO4 particles have no sunlight term to scale; volumetric receivers port with Physical Sky |
| Pending | Reflections and other secondary views | Stay stock | Need their own camera/depth publication |
| N/A | Distant tree forward receiver | Distant trees receive the multiplier through deferred directional BSDFLight routes | FO4 draws BSDistantTree in the deferred prepass |
