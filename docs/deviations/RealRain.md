# Real Rain

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Pending | Curtains take the cloud's base height, haze and lightning | A cloud base 500 m up, no haze or lightning | Physical Sky is not ported |
| Forced | Rain leaves underwater pixels by the underwater mask | The shells and curtains skip every frame with the camera under water | FO4 has no such mask |
| Forced | Extra drops are instanced copies of the engine's rain | The engine draws its own rain mesh more often, up to 40 times; Drop Density is scaled to the smaller FO4 rain volume | FO4 already draws the mesh once per unit of rain density |
| Forced | The weather's rain density scales Rain Rate directly | Density 7 is ordinary rain, and thunder doubles it | FO4 storms have the same density as rain; Skyrim's have twice as much |
| Divergence | Wind at the weather's full value | Half of it, at most a quarter of the scale | FO4 weathers have about twice Skyrim's wind, and Nuka-World's storm has four times that |
| Divergence | The engine's drift is measured from frame to frame | Read from the rain's own wind | FO4 keeps it in units per second |
| Forced | Lamps light the drops with inverse-square falloff | Light Limit Fix's inverse-square lights do too; the others use a falloff with the same peak and the same half distance | FO4 lights fade out at a radius |
| Divergence | Only spotlights are left out of the drops' lights | Box lights are left out too | FO4 has box lights |
| Divergence | Drops, shells and curtains take Physical Sky's or the weather's sky colors | They take the sky cube that the host renders each frame, clouds included | It holds the sky on screen, and Physical Sky will draw into it |
| N/A | Effects 11 `[RAIN]` preset control and `enbraindrops.png` | | FO4 has no Effects 11 port |
| N/A | Rain Refraction settings migration | | FO4 never shipped Rain Refraction |
