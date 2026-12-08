# HDR Display

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Redirects the game's swap chain and UI targets, then composites into the back buffer | The host owns the swap chain behind the facade: R10 HDR10 on the D3D12 frame-generation presenter, fp16 scRGB on the D3D11 flip presenter, created only when Windows HDR is on at launch; HDR output then follows Windows HDR; the game keeps an R8 back buffer, backed by an fp16 proxy | Presentation is host-owned, and the game must never see the container format |
| Forced | The Reinhard and Hejl curves continue linearly past a branch point before the shoulder | Hable continues linearly past its inflection point, solved at run time from the toe numerator; it is vanilla below that point | FO4's tonemap is Hable, not Reinhard or Hejl |
| Divergence | The UI draws into its own target; the compose scales it by the interface brightness | The UI draws onto the fp16 scene, which is first scaled by 1 / interface brightness; the compose lifts paper white by it | FO4's UI blends depend on the destination color, which a premultiplied layer cannot express |
| Forced | No LUT stage | The gamma LUT grades values above 1 by radial scaling: the color is divided by its largest channel above 1, graded, and scaled back | FO4 grades through 3D LUTs after the tonemap and clamps there |
| Divergence | The pause freeze-frame and TAA history stay 8-bit | The menu background, freeze-frame and TAA history targets are fp16 | The stores copy from the scene target, and the history's gamma luma exceeds 1 in HDR, which UNORM8 clamps |
| Divergence | ReShade has no HDR handling | The hosted runtime runs on the scene before the UI, as scRGB on an fp16 copy | Effects get the HDR scene |
| Divergence | The UI composites over the scene in gamma space | Frame-generation inputs are encoded as the output is: PQ with HDR on, gamma 2.2 with it off | Real and generated frames must match |
| Pending | Bink video white, AutoHDR | Omitted | Their consumers are not ported |
| Divergence | HDR is detected on the swap chain's containing output | Detected on the monitor of the game window | The proxy chain exposes no containing output |
| Divergence | HDR TAA replaces the speed-change history decay with a PQ luma change | TAA keeps the speed-change decay in HDR | The term is on-screen speed, not luma; without it history survives camera moves and trails dark edges |
| Divergence | Exclusive fullscreen only warns | With `bFull Screen=1` presentation stays native and HDR is inactive | The facade does not support exclusive fullscreen |
| Divergence | Depth of field blurs the uncapped HDR tonemap output | With HDR on, the depth-of-field downsample caps each color at 1.0 (paper white) | FO4's aim-down-sights blur spreads HDR highlights, and the gun's depth outline cuts them into squares |
