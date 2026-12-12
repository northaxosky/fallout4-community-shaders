# Global Illumination

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Albedo, normal-roughness and GNMAO targets go to CERT | Converted from the native G-buffer; metalness and occlusion are 0 and opaque hair has a fixed roughness | The FO4 G-buffer keeps no metalness or occlusion, and hair stores its strand direction where glossiness would be |
| Forced | `Ambient` and `Reflection` scales in b6 zero the forward terms | A b7 flag zeroes DALC diffuse and specular, cube environment, screen-space reflections and Screen Space GI in the deferred light, tiled and composite passes | FO4 composes indirect light across the deferred families |
| Forced | Traced light is added unattenuated | It is attenuated by the scene's fog | The deferred composite fogs the scene before the traced light is added |
| Divergence | Composites after water | Composites after the sky and before water | Water refracts the lit scene, so what lies under it keeps its indirect light |
| Divergence | The character light stays on | It is zeroed while Global Illumination traces | FO4 tints this fill light with the ambient color to stand in for bounced light |
| Divergence | Lighting strengths default to 5 | Default 2, like Path Tracing | Calibrated for FO4's light units |
| Pending | Water Indirect Lighting | | Needs a composite after water |
| N/A | Subsurface Scattering and Hair settings | | CERT traces no primary surface in this mode |
| Pending | TruePBR metalness reaches CERT and its reflections are traced | TruePBR surfaces keep their cubemap reflection on top of the traced one | The converted G-buffer carries no metalness or F0, so metals would turn black |
