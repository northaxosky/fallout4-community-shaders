# FrameGeneration

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Separate premultiplied UI texture | Pre-UI HUD-less color plus final color, both in the output encoding | Different capture/composition architecture |
| Pending | Premultiplied UI-redirection producer/consumer | Not ported | |
| Divergence | Geometry-derived motion/depth on transparent first-person pixels | Pixels where the first-person alpha layer changes a color channel by more than half of its brighter value take zero motion and `min(depth, 0.1)`; the rest keep the motion and depth behind the layer | Prepass motion has BLEND coverage gaps |
| Divergence | Reflex off while FG is active | Fixed/dynamic generated-frame controls; Reflex forced on under DLSS-G, off under FSR-G | DLSS-G requires Reflex |
| Divergence | The frame limit caps real frames at the refresh rate, or half of it while generating | Caps only while generating, at the refresh rate divided by the generation factor and never below 60 FPS; DLSS Dynamic gets no cap | Half of a 60 Hz display's rate would hold the game at 30 FPS; Dynamic follows its own target |
| Divergence | FG stays off below 120 Hz unless Force Enable is set | The menu shows the refresh rate and warns below 120 Hz | FG is opt-in here |
| Divergence | FG reset only on HDR parameter change; SR reset never tied to FG | FG reset is requested once per interruption and stays pending until a prepared FG Present consumes it; SR reset follows it only while FG is on | DLSS-G shares `slConstants.reset` with SR, and the FG proxy swapchain unprepares Presents upstream never skips |
