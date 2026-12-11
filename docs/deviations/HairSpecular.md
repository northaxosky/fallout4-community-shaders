# Hair Specular

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| N/A | Kajiya-Kay hair mode with Primary and Secondary Tangent Shift | Marschner only; the mode and both shift sliders are omitted | FO4's native class-1 lobes are already dual-shift Kajiya-Kay |
| Forced | Hair light adds to the lit color after the base color | Marschner light goes into the specular light target | The composite multiplies the diffuse target by albedo |
| Forced | Tangent shift sampled with the mesh UV during lighting | `DFPrepass` reorients the strand to the normal, shifts it and stores it | Deferred lighting has no mesh UV |
| Forced | Strand direction from the vertex tangent | Strand direction always from FO4's hair flow map in MRT3 | FO4 hair stores its flow direction in the G-buffer |
| Forced | Base color multiplied by the hair tint color | No tint multiply | FO4's G-buffer albedo is already tinted by the gradient remap |
| Divergence | Marschner light ignores the hair texture beyond the base color | Direct and ambient Marschner light scale by MRT0 alpha; hair without a gradient stores 1 there | Gradient-remapped hair keeps its grayscale texel there and FO4's primary hair lobe clamps by it; unmasked, the uncolored R lobe lit each hair card as one sheet |
| Divergence | Every light evaluates the full Marschner lobes | Lights without FO4's specular flag keep only the scattered diffuse term | FO4 authors which lights cast specular |
| Divergence | Blended hair shaded with Marschner | Blended hair (soft hairlines, stubble, beards) keeps FO4's non-hair lighting | Its draws alpha-blend MRT3, which holds the hair class and strand direction; the main hair is opaque |
| Pending | SSGI reads the hair facing normal | SSGI reads the G-buffer normal | MRT1 also feeds shadow normal offsets |
| Pending | Every light on hair shades with the Marschner base color | FO4's character light keeps its native lobes on the raw albedo | Its three fixed view-space lobes give Marschner no light direction; no mapping exists yet |
