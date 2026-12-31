# Extended Materials

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Consumers in `Lighting.hlsl` (`PARALLAX`, `LANDSCAPE`) | Marcher runs in the `DFPrepass` pixel stage and offsets albedo, normal and `_s` for textured objects and non-instanced terrain; object LOD, tessellated variants and OG blends excluded | FO4's world frame is deferred |
| Forced | Height in the `_p` slot (objects) and diffuse alpha (terrain) | Height and its pyramid read from the `_s` alpha; non-PBR objects compile without `PARALLAX`, so their march samples one mip coarser | FO4 parallax packs store height in the `_s` alpha |
| Forced | `PARALLAX` technique marks parallax materials | Objects admitted when the `_s` format stores alpha (BC2, BC3, BC7, RGBA8, BGRA8), except decals and alpha-tested overlays; a map whose mip chain stops above 4 texels or whose last mip averages alpha 1 gets `HeightScale` 0, per object and per landscape layer | BGSMs carry no parallax marker; FO4 parallax content follows ENB's `_s` alpha convention, and landscapes mix height maps with BC1/BC5 layers |
| Forced | Each draw picks its height pyramid slice from the feature descriptor | The host binds a one-slice view of the array at t24 for each object draw | FO4 prepass draws carry no per-draw feature descriptor |
| Forced | Pyramids live as long as their texture | A texture that streams in a new mip range gets a new pyramid | FO4 streaming replaces the D3D texture |
| Forced | Six landscape layers | Four normalized weights, layers 5-6 at zero | FO4 landscape has four layers |
| Forced | Terrain Helper displacement layers | Descriptor is 0; terrain parallax follows `EnableTerrain` alone | FO4 has no Terrain Helper |
| Forced | "Enable Legacy Terrain", off by default | "Enable Terrain Parallax", on by default | FO4 has no Terrain Helper, and layers without height stay flat, so mixed landscapes are safe |
| Divergence | Relief depth of 0.1 UV (`maxHeight`) | Every admitted height map gets `HeightScale` 0.5, and PBR land halves its `displacementScale`; non-PBR objects take the same factor | FO4 landscape spans twice Skyrim's world units per UV |
| Divergence | `PARALLAX` marches skinned model-space meshes | Only PBR materials march there; others stay flat | The skinned frame does not follow the UV axes, and non-PBR parallax is inferred from `_s` alpha, not authored |
| Divergence | Parallax soft shadows evaluated in forward lighting (`EnableShadows`) | Prepass writes the sun multiplier to the R channel of the shared auxiliary target at `SV_Target6`; DFLight multiplies the sun shadow by it at t66; the terrain sun-angle gate uses the geometric normal | FO4 lights from the G-buffer |
| N/A | Point-light parallax soft shadows | Not applied | Each light needs its own tangent-space march, which G-buffer lighting cannot repeat |
| N/A | LOD land rebuilt from LAND records | Not applied | FO4 ships baked LOD textures |
| N/A | `bLandSpecular` INI enable | Not applied | FO4 landscape always binds a separate `_s` map |
| Pending | Loaded terrain reads height and color from a terrain virtual texture | Height trace and sun shadow sample the four `_s` layers directly, with the same sample limits | Separate port: page bakes would replay landscape passes in the prepass |
| Superseded | Complex Material (`EnableComplexMaterial`) | Published as 0 | [TruePBR](TruePBR.md) covers it |
