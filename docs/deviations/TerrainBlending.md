# Terrain Blending

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Every output blends by alpha | Colour, normal, motion and parallax shadow lerp; material scalar, class, metadata and vertex AO are replaced where alpha is at least 0.5 | Deferred G-buffer channels carry data that must not be averaged |
| N/A | Blended terrain and object prepass depth replaces main and prepass-copy depth for consumers | Consumers read ordinary depth | Screen-space consumers run after the G-buffer pass, which writes true terrain depth |
| Pending | Meshes flagged `kNoTransparencyMultiSample` skip blending | No exemption | The terrain replay cannot tell which mesh covers a pixel |
| N/A | `bEnableLandFade` forced off | Nothing changed | FO4 land fade darkens albedo and has no alpha path |
