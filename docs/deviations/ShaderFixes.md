# Shader Fixes

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Depth-tap visibility scales the sun glare's alpha | It scales the glare's vertex color | FO4's glare pixel shader writes alpha 1 |
| Forced | Lens flare taps sample depth at dynamic-resolution-adjusted UVs | Taps sample at plain UVs | Under upscaling the pass already reads a render-size depth copy |
