# PBR textures

A PBR material uses up to eight maps. Only RMAOS is required. Color and normal fall back to the vanilla
maps when you leave them out.

| Key | Holds | Save as |
|---|---|---|
| `baseColor` | Color. Alpha is opacity | BC7 sRGB, or BC1 sRGB without alpha |
| `normal` | Surface bumps, DirectX style (green down) | BC5 or BC7, linear |
| `rmaos` | Roughness, metal, ambient occlusion, specular | BC7 linear |
| `displacement` | Height for parallax, in red | BC4 |
| `emissive` | Glow color | BC7 sRGB |
| `palette` | Gradient that colors a [gray base color](#color-palettes) | Uncompressed sRGB |
| `features0` | Extra map for an [effect](effects.md) | Depends on the effect |
| `features1` | Extra map for an [effect](effects.md) | Depends on the effect |

Use sRGB for colors and linear for everything else. An `rmaos` or `normal` map saved as sRGB makes the
surface too shiny and the bumps wrong. A glow map saved as linear looks pale. Always generate mipmaps.

Put your maps under `Data\Textures\pbr\YourMod\`, so they never replace vanilla files.

## Base color

This is the plain color of the surface. Paint no shadows, highlights or dirt shading into it, because
the game adds the light.

For metal, the base color is the color of the reflection.

## Color palettes

Vanilla cars, hair, hard hats and some buildings share one gray texture and take their color from a
small gradient image. Each row of the gradient is one color. The brightness of the gray texture picks the
spot in the row.

- Leave out `baseColor` to keep the vanilla gray texture and its palette. Color swaps keep working.
- For your own version, name a gray `baseColor` and a `palette`.
- If you name only a `baseColor`, the vanilla palette is off. Your texture shows as painted.

```json
"textures": {
  "baseColor": "pbr\\MyMod\\Truck_gray.dds",
  "palette": "pbr\\MyMod\\Truck_grad.dds",
  "rmaos": "pbr\\MyMod\\Truck_rmaos.dds"
}
```

`fGrayscaleToPaletteScale` in the vanilla part picks the row, from 0 (top) to 1 (bottom). For ten colors,
make ten files with the same textures and a different row each. They share the same video memory.

## RMAOS

Four grayscale maps go into one image:

| Channel | Map | Black (0) | White (255) |
|---|---|---|---|
| Red | Roughness | Polished | Matte |
| Green | Metal | Not metal | Metal |
| Blue | Ambient occlusion | Fully shaded | Open |
| Alpha | Specular | No reflection | Normal reflection |

- Metal is black or white. Gray belongs only on worn edges and thin dirt.
- Keep alpha white unless one texture mixes materials. White suits stone, wood, plastic, paint and
  cloth.
- With white alpha, BC1 linear also works and halves the file size.

Substance and most texture sites give you these maps as separate files. Combine them in an image editor,
one per channel. Turn a "glossiness" map into roughness by inverting it.

## Normal

Fallout 4 uses DirectX normal maps. If yours is OpenGL, invert the green channel. A wrong one makes
bumps look like dents.

## Displacement

White is high, black is low and middle gray (128) is the original surface. To change the depth, set
`displacementScale` under `parameters`.

Parallax needs the Extended Materials feature. Without it the surface looks flat.

## Reusing Skyrim PBR textures

Textures made for Skyrim's True PBR work without changes. Ask the author first.

| Skyrim file | Key |
|---|---|
| `name.dds` | `baseColor` |
| `name_n.dds` | `normal` |
| `name_rmaos.dds` | `rmaos` |
| `name_p.dds` | `displacement` |
| `name_g.dds` | `emissive` |
| `name_s.dds` | `features0` |
| `name_cnr.dds`, `name_f.dds` | `features1` |

Skyrim mods set their PBR values in JSON files for PGPatcher, the tool that patches Skyrim meshes. Copy
the values under these names:

| PGPatcher | Here |
|---|---|
| `roughness_scale`, `specular_level`, `displacement_scale` | `roughnessScale`, `specularLevel`, `displacementScale` |
| `subsurface`, `subsurface_foliage` | `subsurface`, `foliage` |
| `multilayer`, `coat_normal` | `twoLayer`, `coatNormal` |
| `coat_diffuse`, `coat_parallax` | `coloredCoat`, `interlayerParallax` |
| `coat_strength`, `coat_roughness`, `coat_specular_level` | `coatStrength`, `coatRoughness`, `coatSpecularLevel` |
| `emissive`, `emissive_scale` | `emissive`, `emissiveScale`, in `common` |
| `fuzz`, `glint` | `fuzz`, `glint`, with their values under `parameters` |
| `parallax` | Nothing; naming a `displacement` map turns it on |

Next: [use the textures in a material](materials.md).
