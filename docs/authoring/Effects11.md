# Effects 11

Set `load = true` under `[features.Effects11]` in `FO4CommunityShaders.toml` and restart the game.
Leave imagespace shader ownership enabled. Install one file at
`Data\Shaders\Effects11.fx`. The feature switch selects the file or the game's tone curve.
Use **Reload Effects11.fx** after an edit. A failed reload keeps the last working effect.
Without a working file, the game draws the frame.

Use one `technique11` with one pixel pass. The host supplies a fullscreen triangle and an RGB10A2 target.
Read the scene from `TextureColor` with `Load`. Return display-encoded RGB in [0, 1] as a `float4`.
The game still applies its fade and gamma pass. Pip-Boy pixels bypass the effect.

```hlsl
Texture2D<float4> TextureColor;

float4 Grade(float4 position : SV_Position) : SV_Target0
{
    float3 scene = max(TextureColor.Load(int3(position.xy, 0)).rgb, 0);
    return float4(pow(scene / (1 + scene), 1.0 / 2.2), 1);
}

technique11 Tone
{
    pass Draw { SetPixelShader(CompileShader(ps_5_0, Grade())); }
}
```

Optional float textures are `TextureBloom` and `TextureAdaptation`. Check each texture's dimensions
before indexing it. A draw that needs a missing input or reduced-resolution bloom uses the game's curve.
Includes, samplers, constant buffers, state changes and additional stages are unsupported.
