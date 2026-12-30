# Effects 11

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Reads the Skyrim scene and writes the processed frame | Reads scene, bloom and luminance at the cinematic blend, then returns the result to that blend | Fallout 4 applies the fade there and runs its gamma pass later |
| Divergence | Selects a preset | Loads [Effects11.fx](../authoring/Effects11.md) and an optional Effects11PostPass.fx | A single file lets authors test a tone curve without installing a preset |
| Forced | Corrects the scene before effects | Unsigned HDR skips dither and bypasses the pass at neutral settings | Adding fixed noise to Fallout 4's unsigned scene adds visible noise to dark surfaces |
| Divergence | Stops the chain when original processing is requested | Runs `ORIGINALPOSTPROCESS` if present, otherwise leaves the frame to the game | Fallout 4 effects can supply their own original curve |
| Forced | The effect can supply its own color grade | Optionally skip the lookup table on the matching scene gamma pass in the same frame | Fallout 4 applies the table after the cinematic pass and needs it for the Pip-Boy |
| Forced | Effects read scene depth | Expose full-size canonical depth after the resolve | Fallout 4 uses distinct first-person and world depth ranges and can render the world at a lower resolution |
| Pending | Full effect chain, editor, weather and lighting controls | One cinematic technique and an optional SDR post-pass | Other stages need their own inputs and lifetime rules |
| Pending | Bloom at reduced render resolution | Falls back to the game curve if the effect reads bloom at reduced resolution | Only part of the bloom texture holds the current frame |
| N/A | ENB preset and binary compatibility | No ENB loader | Community Shaders deactivates when ENB is present |
