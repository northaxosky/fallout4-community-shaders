# Wetness Effects

Upstream's surface wetness drives FO4's native wet response per pixel instead of the global wetness value.

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Forward shading applies wet albedo, gloss and a water lobe | The prepass drives the native albedo fade per pixel and applies upstream's wet albedo on top; the water lobe replaces the native wet gloss, intensity, envmap strength and reflection bit, which return with distance; native rain transition (wet sun specular, cube desaturation) is scaled by shelter, exposure and film coverage through MRT2 alpha | FO4 shades deferred, and its native wet gloss turns every flat surface into a mirror |
| Divergence | Separate water lobe at F0 0.02 | The G-buffer moves toward the water's gloss by the water's share of the reflection, keeps the ground's own reflection weight at that gloss and floors specular intensity to 0.05 over the film's coverage; slopes take the film's normal, while level ground keeps its own and shows ripples through the view-angle weight only | The FO4 G-buffer holds one specular lobe, so metal that outshines the film keeps its own finish |
| Divergence | Wet cubemap lobe scales with smoothness | It scales with smoothness cubed | Full strength made damp roads mirror the sky; puddles keep it |
| Divergence | Porosity falls with the envmap mask | It falls with the surface's own reflection weight | Same rule, read from the FO4 G-buffer |
| Divergence | First-person surfaces get wet like the world | Gun, hands and Pip-Boy show beads only, at half size, which follow the model | The full film turned held metal to chrome, and rigid parts slid under world-space beads |
| Divergence | Rain beads bend the water lobe alone | Beads on skinned and first-person meshes bend the shared normal at 15% | The FO4 G-buffer holds one normal, so full beads emboss the surface below them |
| Divergence | Skinned meshes other than skin get the full rain wetness | They get half | The full film turned cloth to latex |
| Divergence | Cubemap lobe weighted by the environment BRDF | Specular intensity, then envmap strength below 0.5, are raised until the composite's weight reaches 2.5 times that lobe, fading out toward gloss 0.3, and the albedo loses the lobe's share on envmapped materials | The composite has no Fresnel and scales reflections by local light; vanilla intensities run five times reflectance, and half of that matches the sky across vanilla and brighter cube sets; decals blend specular intensity but replace envmap strength |
| Divergence | No screen-space reflections | Puddles and level painted liquids set MRT2.x to 0.5: with Dynamic Cubemaps they take water's screen-space march, unblurred, and without it the native one; the composite weighs their hits by the water lobe alone | FO4 gates SSR per material, blurs it and multiplies it by local light, so sunlit hits outshone the scene |
| Divergence | Puddles come only from rain | Painted liquids (decals with near-unit gloss and intensity: puddles, fresh blood, glossy paint) take the water lobe's view-angle weight and its 0.02 reflectance in sunlight, never above their native wet strength; every decal leaves the ground's envmap slot and strength alone below half opacity; projected ones on floors skip surfaces that tilt away, such as grass, and all of them take screen-space reflections | FO4 paints puddles as decals that reflect ten times more than water, equally from every angle |
| Divergence | PuddleMinWetness defaults to 0.85 | 0.65 | Flat ground peaks near 0.82 at the default puddle wetness, so 0.85 never forms a rain puddle; 0.65 covers about 82% of it |
| Divergence | Wetness fades to zero past 10240 units | Past that range the native global wetness takes over | Loaded terrain there would turn dry beside native-wet LOD |
| Forced | Wetness and PuddleWetness from weather percent and fade thresholds | Wetness is FO4's native global wetness; PuddleWetness is its square while it rises and upstream's quarter-power drying curve, scaled from the peak, while it falls | FO4 accumulates wetness natively and exposes no weather progress for it |
| Forced | Raining is precipitation density over 3.0 | Raining is min(1, density / 7) times FO4's rain transition; base-game rain density 7 is full rain and Nuka-World's 15 clamps; snow is dry | FO4 rain densities |
| Forced | Skinned ripples and rain flow follow the model position | Tessellated skinned meshes use world position with rain flow off | FO4 hull and domain stages cannot be replaced, so the bind pose cannot reach their pixels |
| Forced | Instanced meshes get wet like any other | Instanced draws keep their dry gloss plus the film | FO4 instancing never applies global wetness |
| Pending | Debug overrides and weather analysis | Not ported | |
| N/A | Climate presets | Defaults are upstream's default (Nordic) preset | FO4 has no climate tiers |
| N/A | Weather transition speed | | FO4 accumulates wetness natively at fWetSpeed and fDrySpeed |
| Forced | Vanilla ripples off passes a cleared flag to the engine | The ripple meshes are hidden every frame and the engine keeps its flag | FO4 reads the same flag for native surface wetness, and sets it only when rain starts or stops |
| Divergence | Water rings reflect along their full normal | The ring normal bends until its reflection clears the horizon, as on puddles | The live cube is black below the horizon and filled the rings with dark patches |
| N/A | Flowmap ripples | | FO4 water has no flowmap path |
