# Shader Fixes

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Depth-tap visibility scales the sun glare's alpha | It scales the glare's vertex color | FO4's glare pixel shader writes alpha 1 |
| Forced | Lens flare taps sample depth at dynamic-resolution-adjusted UVs | Taps sample at plain UVs | Under upscaling the pass already reads a render-size depth copy |
| Forced | Landscape seams blend 6 engine layers | 4 engine layers | FO4 draws at most 4 textures per land quad |
| Forced | Borrowed layers bring specular power | They bring the `_s` map and wetness values | FO4 land materials hold those instead |
| Divergence | Landscape seams need TruePBR loaded | They work without it | Most FO4 ground is not PBR |
| Pending | Seams blend against unloaded cells | Only against cells loaded in the session | Unloaded cells need their LAND records read off the render thread |
| Divergence | No counterpart | Distant land triangles are split at cell borders on load | FO4 lowers distant vertices inside the loaded area, which pulled crossing triangles down outside it |
| Divergence | No counterpart | Previous transforms are corrected for player updates, sequence positioning, frozen or menu frames and LOD and landscape draws; the loading menu is skipped. BLEND motion gaps are not repaired | The prepass projects from world and previousWorld, so stale transform history feeds native motion |
| Divergence | No counterpart | VC grass under tree or spline wind writes its previous gust to the motion lane | Stock reuses the current gust, so grass wind motion is zero |
