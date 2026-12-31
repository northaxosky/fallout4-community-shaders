# PBR material reference

A PBR material is a `.bgsm` file written as JSON, with a `TruePBR` object beside the vanilla keys:

```json
"TruePBR": {
  "version": 2,
  "common": { "uvScale": [2, 2] },
  "textures": { "rmaos": "pbr\\MyMod\\Crate_rmaos.dds" },
  "features": { "fuzz": true },
  "parameters": { "fuzzColor": [0.8, 0.8, 0.8], "fuzzWeight": 0.5 }
}
```

Only `textures` with `rmaos` is required. A missing parameter takes the default below. Differences from
Skyrim CS are in [deviations](../../deviations/TruePBR.md).

## Files

| Path | Applies to |
|---|---|
| The material path in a mesh or material swap | Objects, mesh decals, grass and hair |
| `Materials\PBRTextureSets\<EditorID>.bgsm` | Ground and projected decals with that texture set. Vanilla keys are ignored |

A texture set can also name a PBR `.bgsm` as its material. The file named after its editor ID wins.

## Errors

The log names the file and the problem.

| Problem | Result |
|---|---|
| Unknown key | Ignored |
| Parameter out of range | `subsurfaceBalance` and the `thinSurface` numbers are clamped. Others are used as written |
| Wrong value type, unknown `alphaBlendMode`, bad `alphaTestRef`, `version` other than 2, no `rmaos` | The `TruePBR` block is refused and the object looks vanilla |
| Skin tint or facegen material | Refused; it stays vanilla |
| JSON syntax error | The game loads a blank material |
| File does not start with `{`, for example UTF-8 with BOM | The game does not read it as JSON |

## Common

These override the vanilla keys for the PBR version only.

| Key | Value |
|---|---|
| `tileU`, `tileV` | `true` or `false` |
| `uvOffset`, `uvScale` | Arrays of 2 numbers |
| `alpha` | Number |
| `alphaBlendMode` | `None`, `Standard`, `Additive` or `Multiplicative` |
| `alphaTest` | `true` or `false` |
| `alphaTestRef` | Whole number, 0 to 255 |
| `refraction`, `refractionFalloff` | `true` or `false` |
| `refractionPower` | Number |
| `modelSpaceNormals` | `true` or `false` |
| `emissive`, `externalEmittance` | `true` or `false` |
| `emissiveColor` | Array of 3 numbers |
| `emissiveScale` | Number |

## Textures

Paths are relative to `Data\Textures`. Maps that vanilla lacks belong under `pbr\`. A missing
`baseColor`, `normal` or `emissive` takes the vanilla map, or the texture set's own. A missing `palette`
takes the vanilla one only when `baseColor` is missing too.

| Key | Channels | Required |
|---|---|---|
| `baseColor` | RGB color, A opacity | No |
| `normal` | DirectX normal map, green down | No |
| `rmaos` | R roughness, G metallic, B ambient occlusion, A specular | Yes |
| `emissive` | RGB color | No |
| `palette` | RGB color. Green of `baseColor` picks the column, `fGrayscaleToPaletteScale` or the color swap picks the row | No |
| `displacement` | R height, G fuzz roughness with `fuzzRoughnessTexture` | With `interlayerParallax` |
| `features0` | Subsurface color and opacity, or coat color and strength | No |
| `features1` | Fuzz color and weight, or coat normal and coat roughness | With `coatNormal` |

With a palette, red vertex color shifts the row and tints nothing, as in vanilla. A palette does nothing on
ground, projected decals, grass, cutout trees or model space normals, or on a cutout or see-through
material that glows. Do not turn on alpha test and alpha blend together with a palette. The game lacks
some of those shaders, so the mesh can disappear.

## Features

All default to `false`. In a conflict, `twoLayer` wins over `hairMarschner`, and `hairMarschner` wins
over the rest. `fuzz` wins over `glint`.

| Key | Needs | Cannot combine with |
|---|---|---|
| `subsurface` | | `twoLayer`, `hairMarschner` |
| `twoLayer` | | `subsurface`, `fuzz`, `glint`, `foliage`, `thinSurface`, `hairMarschner` |
| `coloredCoat` | `twoLayer` | `hairMarschner` |
| `interlayerParallax` | `twoLayer` | `hairMarschner` |
| `coatNormal` | `twoLayer` | `hairMarschner` |
| `fuzz` | | `glint`, `twoLayer`, `hairMarschner` |
| `glint` | | `fuzz`, `twoLayer`, `hairMarschner` |
| `thinSurface` | | `twoLayer`, `hairMarschner` |
| `foliage` | | `twoLayer`, `hairMarschner` |
| `hairMarschner` | | Every other feature |

## Parameters

Colors are arrays of 3 numbers. The last 4 keys go inside a `glintParameters` object.

| Key | Default | Range |
|---|---|---|
| `roughnessScale` | 1 | 0 or more |
| `specularLevel` | 0.04 | 0 to 3 |
| `displacementScale` | 1 | 0 or more |
| `subsurfaceColor` | 0, 0, 0 | 0 or more |
| `subsurfaceOpacity` | 0 | 0 to 1 |
| `subsurfaceBalance` | 0.75 | 0 to 1; share of the light that reaches the far side |
| `coatColor` | 1, 1, 1 | 0 or more |
| `coatStrength` | 1 | 0 to 1 |
| `coatRoughness` | 1 | 0 to 1 |
| `coatSpecularLevel` | 0.04 | 0 to 1 |
| `fuzzColor` | 0, 0, 0 | 0 or more |
| `fuzzWeight` | 0 | 0 to 1 |
| `fuzzRoughness` | -1 | Below 0 keeps the base roughness |
| `fuzzRoughnessTexture` | `false` | `true` or `false`; `displacement` green replaces `fuzzRoughness` |
| `thinSurfaceSpecularWeight` | 0.5 | 0 to 1; reflection of the front side |
| `thinSurfaceBackSpecularWeight` | 0.5 | 0 to 1; reflection of the back side |
| `thinSurfaceBackRoughnessScale` | 1 | 0 to 3; multiplies roughness on the back side |
| `screenSpaceScale` | 1.5 | 1 or more; sparkle size on screen |
| `logMicrofacetDensity` | 40 | 1 to 40; lower gives fewer, stronger sparkles |
| `microfacetRoughness` | 0.015 | 0.005 to 0.3; how wide each sparkle spreads |
| `densityRandomization` | 2 | 0 to 5; how uneven the sparkles are |
