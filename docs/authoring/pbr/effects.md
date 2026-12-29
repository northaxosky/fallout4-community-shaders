# PBR effects

Most materials need none of these. Add one when the surface calls for it.

| Surface | Effect |
|---|---|
| Velvet, wool, felt | [Fuzz](#fuzz) |
| Car paint, varnish, ice | [Clear coat](#clear-coat) |
| Snow, glitter, rough minerals | [Glint](#glint) |
| Wax, marble | [Subsurface](#subsurface) |
| Leaves, paper, thin cloth | [Thin surface](#thin-surface) |

Each effect has a switch under `features` and settings under `parameters`. Add both blocks to `TruePBR`,
beside `version` and `textures`.

Clear coat cannot be combined with any other effect here. Fuzz and glint cannot be combined either.

## Fuzz

Tiny fibers that catch light at the edges.

![Plain blue ball beside one with orange fuzz](images/fuzz.jpg)

```json
"features": { "fuzz": true },
"parameters": { "fuzzColor": [0.8, 0.4, 0.1], "fuzzWeight": 1 }
```

Set both values. The color starts black and the weight starts at 0, which shows nothing.

Optional map in `features1` (BC7 sRGB): fuzz color, with weight in alpha. On leaves and thin surfaces
with `subsurface`, only the alpha works.

## Clear coat

A second, smooth layer over the surface.

![Matte red, red with a clear coat, and a blue coat over gold metal](images/coat.jpg)

```json
"features": { "twoLayer": true },
"parameters": { "coatRoughness": 0.1 }
```

Set `coatRoughness`. It starts at 1, which looks dull.

Three more switches go beside `twoLayer`:

- `coloredCoat` covers the color below with `coatColor`. Lower `coatStrength` to let it show through.
- `coatNormal` gives the coat its own bumps. It needs a `features1` map (BC7 linear): coat normal, with
  roughness in alpha.
- `interlayerParallax` puts depth between the coat and the surface, as in ice. It needs a
  `displacement` map and Extended Materials. White is at the coat, and darker is deeper.

Optional map in `features0` (BC7 sRGB): coat color, with strength in alpha. The color needs
`coloredCoat`.

## Glint

Small sparkles that change as the camera moves.

![Plate with density 20 above a plate with density 40](images/glint.jpg)

```json
"features": { "glint": true },
"parameters": { "glintParameters": { "logMicrofacetDensity": 20 } }
```

Lower `logMicrofacetDensity` for fewer and stronger sparkles. The default of 40 looks smooth, as on the
lower plate.

## Subsurface

Light that enters the surface and comes out elsewhere.

![Plain ball beside one with orange subsurface](images/subsurface.jpg)

```json
"features": { "subsurface": true },
"parameters": { "subsurfaceColor": [1, 0.35, 0.15], "subsurfaceOpacity": 0.3 }
```

Set `subsurfaceColor`. It starts black, which shows nothing here and turns leaves dark.
`subsurfaceOpacity` 0 lets the most light through and 1 blocks it.

Optional map in `features0` (BC7 sRGB): subsurface color, with opacity in alpha.

## Thin surface

A flat sheet lit from both sides. Combine it with `subsurface`, so light shines through:

```json
"features": { "thinSurface": true, "subsurface": true },
"parameters": { "subsurfaceColor": [1, 1, 1], "subsurfaceBalance": 0.75 }
```

`subsurfaceBalance` is the share of that light that reaches the far side.

For leaves, use `foliage` in place of `thinSurface`. Shadows from nearby leaves then look lighter.
[Tree materials](materials.md#plants) do not need the switch.

Every setting is in the [reference](reference.md).
