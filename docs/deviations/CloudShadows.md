# Cloud Shadows

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Pending | Per-layer occlusion cubes and `CloudSelfShadowTexture` (t26) for cloud self-shadowing | One composite occlusion cube; cloud layers do not shadow each other | Only Physical Sky's vanilla cloud relighting consumes the layers, and t26 is Screen Space GI's |
| Forced | Occlusion refreshes with the engine's reflection cube render | The host renders one polar and one side face per frame from the current sky root, so each side face updates every fourth frame | FO4 renders no reflection cube natively and moves the sky before the world camera snapshot |
| Divergence | Particle sun term shadowed by clouds | Not applied, except to soft falloff volumes; an extension candidate | Other unlit FO4 effects have no sun term |
| N/A | Legacy volumetric-lighting consumer | | FO4 godrays are native GFSDK |
| N/A | `BSParticleShader` receiver | | FO4 never draws the particle shader |
| Divergence | Every cloud layer is captured | Layers centered at or below the cloud node's horizon are not: `Clouds.nif`'s opaque FogRing fill is not cloud | FO4 ships a below-horizon fill layer that would shadow every low-sun receiver |
| Forced | Cloud lookup follows the directional light direction | It follows the drawn sun disc; lighting keeps the light direction | FO4 holds the light at least 27.6 degrees above the horizon while the disc sets |
| Forced | Occlusion bound while its own captures span one cube of presented frames | Same window in world frames (four, one side face each), and only while the host sky cube is valid | World frames stand still through loads and menus; only the host cube's invalidation catches a load or interior |
