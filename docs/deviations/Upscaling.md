# Upscaling

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | FrameBuffer-adjusted samples in `ISReflectionsRayTracing` | Unadjusted b4 clamp; the SSLR chain (prepass, raytracing, blur H/V) runs in one full-proxy pass at render resolution and is copied back for water and composite; the SSLR pass swaps in the static unit-UV fullscreen triangle | FO4 has no previous-frame reflection sample, and under dynamic resolution the baked dynamic triangle spans [0, ratio] of the proxy, which slid and dropped reflections |
| Pending | World-projection SDK depth (SR and FG) | Native partitioned depth is copied into typed R32_FLOAT, padded with sky=1; canonical t17 is not consumed | Typed storage does not reconcile projection partitions |
| Forced | Depth/refraction resolve writes SAOCameraZ MRT1 | Writes RefractionNormals and SV_Depth without SAOCameraZ | FO4 has no SAOCameraZ attachment |
| Divergence | `SharedData::MipBias` is constant for the frame | Nonzero only inside the `DeferredPrePass` and `Forward` windows (b5 patched at window open and close); shadow, occlusion, cube and menu draws through the same owned shaders read 0 | One frame-wide b5; the bias is scoped to the upscaled view |
| Forced | Imagespace shaders apply the dynamic-resolution ratio in fp32 per pixel | Imagespace fullscreen VS corrects the engine's fp16 dynamic-resolution TEXCOORD in fp32 | FO4 bakes the ratio into an fp16 UV buffer |
| Forced | Jitter and dynamic resolution published into the Skyrim viewport | Equivalent offsets and ratios published after FO4's native `UpdateTemporalData`, preserving top-left active-region proxies | FO4 state and target-manager layout |
| Forced | Menus and offscreen cameras render after upscaling | Interface3D and local-map callbacks run after the pre-tonemap resolve at ratio 1; Pip-Boy and local-map draws are also forced unscaled when the resolve fails; offscreen cameras (precipitation, facegen) lock dynamic resolution | FO4 runs these callbacks inside Render_UI |
| Forced | Imagespace effects sample depth, refraction normals, velocity and the Pip-Boy/VATS masks at plain UV | After super resolution these targets are nearest-upscaled to full extent and the chain runs at ratio 1 with the unit triangle | FO4 bakes the render ratio into the dynamic triangle UVs and reads these targets unscaled |
| Divergence | Motion blur and dilated provider motion share one texture | Chain velocity comes from the undilated engine target, not the DLSS-dilated copy | The copy is stale on spatial-fallback frames |
| Divergence | `motionVectorsDilated` is true for DLSS | Stays false | One set of Streamline constants also describes the undilated motion DLSS-G reads, and the DLSS plugin ignores the flag |
| Divergence | Direct FidelityFX FSR3 dispatch | Streamline FSR3/FSR4 D3D12 providers; the encoder writes undilated motion for FSR | In-house SDK/backend |
| Divergence | FSR quality ratio for all providers | SDK render-size queries, quality 0-4, provider-specific sizing | DLSS/FSR optimal extents |
| Divergence | Provider selection and `upscaleMethodNoDLSS` | FSR4 is a method value; one SR preference is persisted | |
| Divergence | D3D11 RCAS | D3D12 RCAS, DLSS only, on the pre-tonemap provider output | In-house backend |
| Divergence | The manual frame limit needs Reflex | Reflex or Anti-Lag 2 applies it, and a timer does when neither can | FSR frame generation turns Reflex off, and other GPUs have no backend |
| Divergence | Low latency mode defaults to off | Reflex or Anti-Lag 2 defaults to on | It cuts input delay at no picture cost |
| Divergence | Preset defaults to 0, which picks J/M/L by GPU series and quality mode | Preset defaults to K; 0 leaves NVIDIA's per-mode choice | K costs less at Performance and Ultra Performance |
| Forced | Reactive from the engine TAA mask; transparency from water normal.z | FSR 3 reactive from the color difference across the alpha phase; transparency from the water stencil class; DLSS and FSR 4 reactive zero | FO4 has no TAA mask target or water normal.z; current DLSS models ignore the bias mask and FSR 4 does not need one |
| Forced | Underwater-mask color target upscale (`UnderwaterMaskUpscalePS`) | The above-water stencil (255) of the main depth-stencil is rewritten at full extent after super resolution, nearest, without jitter removal, while the split-screen depth of field is active | FO4 draws the mask as an unjittered stencil quad, and the consumer tests it in fixed function |
| Divergence | Engine TAA history rejection stays stock | Near water-flagged pixels keep luma-clamped history like distant water (`UPSCALING_TAA`) | Stock FO4 drops history there, so alpha-tested plants under the water plane shimmered |
