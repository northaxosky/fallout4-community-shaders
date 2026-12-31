# Screenshot

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Divergence | Own hotkey, set on the page; suppresses the game's capture by clearing `bAllowScreenShot` | The Take Screenshot action (Print Screen by default), Take Screenshot Now and DevBench queue the engine's screenshot; the feature saves that request and `DisableVanillaScreenshot` skips the engine's file for it | The engine consumes one queued flag per frame. The menu library edits action keys in its own Settings, so the page only shows the key |
| Forced | Reads the back buffer after HDR conversion | Under HDR Display the frame, or its pre-UI copy, is encoded at the engine's screenshot step (PQ BT.2020 for HDR PNG, gamma 2.2 otherwise) | The back buffer is the fp16 frame before the presenter encodes it |
| Divergence | SDR captures are the pre-interface scene | Print Screen includes the interface; `CaptureWithoutInterface` and Take Screenshot Now save the scene alone | FO4's own screenshot includes the interface |
| Pending | Free-form crop editor with saved presets and a live preview | Centered aspect presets (16:9, 21:9, 32:9, 4:3, 1:1), no preview | Not built yet; it needs the drag input that ABI 3 of the menu library adds |
| Divergence | HDR PNG from R10 or fp16 back buffers | R10 PQ only | The compose pass writes R10 |
| Divergence | HDR AVIF (`HdrUseAvif`) | PNG only | The AVIF encoder would more than double the DLL for files about 40% smaller |
| N/A | SDR BMP (`SdrUsePng`) | SDR is always PNG | Lossless PNG covers it |
| N/A | `DisableVanillaScreenshot` also drops a queued multi-screenshot | | No FO4 input queues a multi-screenshot |
