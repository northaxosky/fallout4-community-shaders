# TruePBR materials

Enable `[features.TruePBR] load = true`, then restart. Materials without PBR data render as before.
Differences from Skyrim CS are in [deviations](../../docs/deviations/TruePBR.md).

A PBR material is a JSON BGSM: the vanilla keys plus one `TruePBR` object. Any mesh, decal or grass
that names the file uses it. Hair BGSMs work too. Skin tint and facegen materials stay vanilla.
A named NPC with a pre-generated FaceGen mesh takes PBR hair only when that mesh names the BGSM.

```json
"TruePBR": {
  "version": 2,
  "textures": {
    "baseColor": "pbr\\MyMod\\Crate_d.dds",
    "normal": "pbr\\MyMod\\Crate_n.dds",
    "rmaos": "pbr\\MyMod\\Crate_rmaos.dds",
    "features1": "pbr\\MyMod\\Crate_fuzz.dds"
  },
  "features": { "fuzz": true },
  "parameters": { "roughnessScale": 0.9, "fuzzWeight": 0.5 }
}
```

An omitted parameter takes the default below. An optional `common` object overrides vanilla keys for the
PBR version. Omitted `baseColor`, `normal` and `emissive` paths take the vanilla diffuse, normal and glow maps.
The `common` keys are `tileU`, `tileV`, `uvOffset`, `uvScale`, `alpha`, `alphaBlendMode` (`None`, `Standard`,
`Additive` or `Multiplicative`), `alphaTest`, `alphaTestRef`, `refraction`, `refractionFalloff`,
`refractionPower`, `modelSpaceNormals`, `emissive`, `emissiveColor`, `emissiveScale` and `externalEmittance`.
An unknown key is ignored, and an out-of-range number is used or clamped; the log names both. A wrong value
type, another `version` or a missing `rmaos` rejects the `TruePBR` object, and the TruePBR page of the menu
shows the reason. That page also edits loaded materials live and saves them.

## Texture sets

Landscape textures and projected decals take a material from
`Materials\PBRTextureSets\<EditorID>.bgsm`, named after the texture set's editor ID. Base color, normal
and emissive fall back to the texture set's own slots, and the vanilla keys are ignored. A texture set
whose material path names a PBR BGSM takes that file; a file named after its editor ID wins.

## Textures

Paths are relative to `Data\Textures`. Maps that vanilla lacks belong under `pbr\`.

| Key | Channels | Required |
|---|---|---|
| `baseColor` | RGB color, A opacity | Yes |
| `normal` | DirectX normal map, green down | Yes |
| `rmaos` | R roughness, G metallic, B ambient occlusion, A specular | Yes |
| `emissive` | RGB color | No |
| `displacement` | R height, G fuzz roughness with `fuzzRoughnessTexture` | With `interlayerParallax` |
| `features0` | Subsurface color and opacity, or coat color and strength | No |
| `features1` | Fuzz color and weight, or coat normal and coat roughness | With `coatNormal` |

## Features

All default to `false`. When features conflict, `twoLayer` wins over `hairMarschner`, which wins over the
rest; `fuzz` wins over `glint`.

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

Colors are arrays of 3 numbers. The glint keys sit inside a `glintParameters` object.

| Key | Default | Range |
|---|---|---|
| `roughnessScale` | 1 | 0 or more |
| `specularLevel` | 0.04 | 0 to 3 |
| `displacementScale` | 1 | 0 or more |
| `subsurfaceColor` | 0, 0, 0 | 0 or more |
| `subsurfaceOpacity` | 0 | 0 to 1 |
| `subsurfaceBalance` | 0.75 | 0 to 1 |
| `coatColor` | 1, 1, 1 | 0 or more |
| `coatStrength` | 1 | 0 to 1 |
| `coatRoughness` | 1 | 0 to 1 |
| `coatSpecularLevel` | 0.04 | 0 to 1 |
| `fuzzColor` | 0, 0, 0 | 0 or more |
| `fuzzWeight` | 0 | 0 to 1 |
| `fuzzRoughness` | -1 | Below 0 keeps the base roughness |
| `fuzzRoughnessTexture` | `false` | `true` or `false`; `displacement` green replaces `fuzzRoughness` |
| `thinSurfaceSpecularWeight` | 0.5 | 0 to 1 |
| `thinSurfaceBackSpecularWeight` | 0.5 | 0 to 1 |
| `thinSurfaceBackRoughnessScale` | 1 | 0 to 3 |
| `screenSpaceScale` | 1.5 | 1 or more |
| `logMicrofacetDensity` | 40 | 1 to 40 |
| `microfacetRoughness` | 0.015 | 0.005 to 0.3 |
| `densityRandomization` | 2 | 0 to 5 |
