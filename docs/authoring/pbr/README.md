# PBR materials for mod authors

TruePBR gives Fallout 4 the physically based materials that Blender, Substance and most current games
use. A PBR material describes the surface: its color, how rough it is and whether it is metal.

| Page | Covers |
|---|---|
| This page | A first working material |
| [Textures](textures.md) | Which maps to make and how to save them |
| [Materials](materials.md) | Objects, ground, decals, plants and hair |
| [Effects](effects.md) | Cloth, clear coat, sparkles and light passing through |
| [Reference](reference.md) | Every key, default and limit |

## How it works

1. Every object names a material file, such as `RockBoulders.bgsm`. That file names the textures.
2. The game reads a `.bgsm` in two forms: binary, or JSON, which is text you can edit. Vanilla files are
   binary.
3. You save the file as JSON and add a `TruePBR` block with your textures and settings. The name stays
   `RockBoulders.bgsm`.
4. Community Shaders reads the block and draws the object as PBR.
5. Without Community Shaders, the game ignores the block and draws the vanilla material.

A PBR mod for an object is one material file plus its textures. The mesh and plugin stay as they are.

## What you need

- Fallout 4 Community Shaders with TruePBR. Version 0.6.0 does not have it; use a newer release or the
  development build from [Releases](https://github.com/northaxosky/fallout4-community-shaders/releases).
- [DearModdingUI](https://github.com/Dear-Modding-FO4/DearModdingUI) for the in-game menu.
- [Material Editor](https://www.nexusmods.com/fallout4/mods/3635) by ousnius.
- A BA2 extractor, such as Archive2 from the Creation Kit.
- An image editor that saves DDS files, such as Paint.NET.
- A text editor.

In the game, press **End** and open Community Shaders. Turn on **True PBR** under **Materials** and
restart.

## Your first material

This turns the common gray boulder into a PBR material. It needs one new texture and reuses the vanilla
color and normal maps.

### 1. Get the vanilla material

Extract `Materials\Landscape\Rocks\RockBoulders.BGSM` from `Fallout4 - Materials.ba2`. Put it in your
mod under the same path.

### 2. Convert it to JSON

1. Open the file in Material Editor.
2. **Alpha Blend Mode** says **Unknown**. Set it to **None**.
3. Turn on **File > Serialize to JSON**.
4. Save over the file, with the same name.

Open the file in a text editor. It is now readable and starts with `{`.

Check the blend mode on every file you convert, because most vanilla materials say **Unknown**. In a
JSON file the game treats that as transparency, and a solid object can disappear.

### 3. Make the RMAOS texture

RMAOS is the one map every PBR material needs. It stores roughness, metal, ambient occlusion and
specular in the four channels of one image.

Fill a 64 x 64 image with red 255, green 0, blue 255 and alpha 255. It looks magenta. This means fully
rough, not metal, no shading and normal reflection. Save it as a linear BC7 DDS to
`Textures\pbr\MyMod\Boulder_rmaos.dds`.

### 4. Add the PBR block

Go to the last line before the final `}` in the file. Add a comma at its end, then paste this below it:

```json
  "TruePBR": {
    "version": 2,
    "textures": {
      "rmaos": "pbr\\MyMod\\Boulder_rmaos.dds"
    },
    "parameters": {
      "roughnessScale": 0.25
    }
  }
```

The end of the file now looks like this:

```
  "sWrinklesTexture": "",
  "TruePBR": {
    ...
  }
}
```

Paths start inside `Data\Textures` and use two backslashes. `roughnessScale` multiplies the red channel,
so 0.25 makes this rock look polished and easy to spot.

Material Editor 1.9 removes the `TruePBR` block when it saves the file. Make every later change in the
text editor or in the game.

### 5. Look at it in the game

Start the game, open the console and place a boulder:

```
player.placeatme 2F79B
```

The boulder has sharp highlights, and so does every other boulder that uses this material.

### 6. Tune it live

1. Press **End** and go to **Community Shaders > Materials > True PBR**.
2. Under **Material Settings**, open the **Material** list, search for `rockboulders` and select it.
3. Move **Roughness Scale** toward 1. The boulder turns matte while you watch.
4. Press **Save** to write the value into the material file.

Changes made in a text editor show after a restart.

## When it does not work

The **True PBR** page shows how many PBR files loaded. The log,
`Documents\My Games\Fallout4\F4SE\FO4CommunityShaders.log`, names each refused file and the reason.

| What you see | Likely cause |
|---|---|
| Vanilla look, 0 files loaded | TruePBR is off, or another mod replaces the material file |
| Vanilla look, and the log says "is not applied" | The log line gives the reason |
| Wrong look, and nothing in the log | The `rmaos` path is wrong or the file is missing |
| Invisible or see-through object | `eAlphaBlendMode` says `Unknown`; change it to `None` |
| The PBR block is gone | Material Editor 1.9 saved the file after you added it |
| Blank material | A JSON mistake, often a missing comma or a single backslash |
