# Effects 11

Set `load = true` under `[features.Effects11]` in `FO4CommunityShaders.toml` and restart the game.
Leave imagespace shader ownership enabled. Install the cinematic effect at
`Data\Shaders\Effects11.fx`. The feature switch selects the file or the game's tone curve.
Use **Reload effects** after an edit. A failed reload keeps the last working effect.
Without a working file, the game draws the frame.

Use one pixel pass per `technique11`. The host supplies a fullscreen triangle and an RGB10A2 target.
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

## Scene depth

Either pass can read `Texture2D<float> TextureDepth` at the same pixel coordinates as its color input.
Depth uses the world projection for both first-person and world geometry. It is nonlinear, with 1 at
the far plane. A pass that reads depth needs a current camera and full-size depth matching the scene.
The game draws the frame if either is missing. Techniques that do not read depth skip this work.

## Original post-processing

An effect can add a second technique named `ORIGINALPOSTPROCESS`. With **Use original post-processing**
on, the host runs that technique instead of the default. If it is missing, the game draws the frame.
Switching back restores the default without a reload.

The default must read `TextureColor`. The optional technique can omit it. Each technique declares
its own inputs. A bad pass in either technique rejects the whole edit and keeps the previous file.

## Optional SDR post-pass

Set `EnablePostPassShader = true` in the feature settings and put `Effects11PostPass.fx` beside
`Effects11.fx`. The post-pass runs after the selected technique and before the game's fade.
If the file is missing, the selected technique supplies the result directly. Reload checks both
files together. An invalid edit keeps the previous pair.

Use a single technique with one pixel pass. `TextureColor` and `TextureOriginal` both refer to
the first pass's display-encoded RGB10A2 output. Read either or both. Return display-encoded RGB
in [0, 1]. Leave gamma to the game.

## Game color filter

Leave `UseOriginalColorFilter` on to apply the game's color lookup table. Turn it off if your
effect already grades the image. The effect and the game's gamma pass must both read `kMain`
and write `kMainCopy` in the same frame. Gamma and alpha stay intact. Other targets, a fallback
to the game curve or an open Pip-Boy keep the game filter.

## Color correction

Brightness and Gamma curve affect only `TextureColor`. Both default to 1. The game keeps control of bloom
and luminance. The unsigned HDR scene passes through unchanged at the defaults. Signed FP16 uses the absolute
RGB values and adds dither after correction, including at the defaults.

Under `[features.Effects11.settings]`, `Brightness` multiplies the result of raising each channel to
`GammaCurve`. For example, set `Brightness = 0.99` to reduce scene intensity by one per cent before the effect.
Switch the feature off to compare with the game's own curve.
