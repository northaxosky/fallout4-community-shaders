# PBR materials by object type

| You want PBR on | Edit |
|---|---|
| Objects, weapons, armor, plants, hair | The `.bgsm` file that the mesh names |
| Ground, blood, leaves and other projected decals | A new file named after the texture set |

Both files work loose or packed in a BA2.

## Objects

Open the mesh in NifSkope and select a shape. The name of its `BSLightingShaderProperty` is the
material path. A mesh with several shapes can name several files.

Convert the vanilla file to JSON first, as in [step 2](README.md#2-convert-it-to-json) of the first
material.

- To retexture a vanilla object, put your file at the vanilla path. Every object that uses that file
  changes.
- For your own mesh, use your own path. Material swaps to a PBR file also work.

The vanilla part of the file still controls how the mesh behaves: two-sided, decal, cutout,
transparency, shadows and wind. PBR replaces the textures, the shine and the cube map.

### Different settings for the PBR version

Settings in a `common` block apply only to the PBR version. This one repeats the PBR textures twice as
often. Players without Community Shaders keep the vanilla tiling.

```json
"TruePBR": {
  "version": 2,
  "common": { "tileU": true, "tileV": true, "uvScale": [2, 2] },
  "textures": { "rmaos": "pbr\\MyMod\\Wall_rmaos.dds" }
}
```

### Glow

Set an `emissive` map and turn glow on:

```json
"TruePBR": {
  "version": 2,
  "common": { "emissive": true, "emissiveColor": [1, 1, 1], "emissiveScale": 2 },
  "textures": {
    "rmaos": "pbr\\MyMod\\Sign_rmaos.dds",
    "emissive": "pbr\\MyMod\\Sign_g.dds"
  }
}
```

## Ground

Most vanilla ground has no material file, so you create one.

1. Open the plugin in FO4Edit and find the texture set (TXST) of the ground texture.
2. Note its editor ID, for example `LandscapeDirtGravel01`.
3. Create `Materials\PBRTextureSets\LandscapeDirtGravel01.bgsm` in a text editor.
4. Write only the PBR block:

```json
{
  "TruePBR": {
    "version": 2,
    "textures": {
      "baseColor": "pbr\\MyMod\\Gravel.dds",
      "normal": "pbr\\MyMod\\Gravel_n.dds",
      "rmaos": "pbr\\MyMod\\Gravel_rmaos.dds",
      "displacement": "pbr\\MyMod\\Gravel_p.dds"
    }
  }
}
```

No plugin is needed. Only `rmaos` is required. Color and normal come from the texture set when you leave
them out.

Ground supports parallax and glints. The other effects do nothing there.

PBR and vanilla ground can meet, but the change can show. Convert all the ground textures of an area
together for the best result.

## Decals

- A decal that is its own mesh uses the material file of that mesh.
- Blood, scorch marks and leaves are projected from a texture set. Give them a file as for ground, for
  example `Materials\PBRTextureSets\DecalBloodHit01.bgsm`. The base color needs an alpha channel for
  the shape.

The [effects](effects.md) do nothing on decals or on see-through surfaces. Projected decals also have no
parallax.

## Plants

- Tree leaves need the `subsurface` [effect](effects.md#subsurface) and a `subsurfaceColor`. Leaf
  lighting turns on by itself when **Tree** is on in the vanilla material.
- Other plants also need the `foliage` switch.
- Grass works like an object. Clear coat and glints do nothing on it.

## Hair

Edit the hair's `.bgsm` like any object. Hair color choices in the game work through a
[palette](textures.md#color-palettes), so leave out `baseColor` or name a gray one with a `palette`.

For hair-style highlights, add `"features": { "hairMarschner": true }`.

Many named NPCs have a prebuilt face mesh. If your hair file has a new path, that mesh must name it.

## What stays vanilla

- Skin, faces and eyes.
- Effect materials (`.bgem`).
- Distant ground. Distant objects too, unless their LOD mesh names a PBR file.
