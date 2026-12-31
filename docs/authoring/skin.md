# Skin materials

A skin material file gives one skin texture its own look. Advanced Skin reads it for every character that
shows the texture. The mesh, plugin and `.bgsm` stay as they are. Files made for Skyrim Community Shaders
load, if their textures exist.

## Name the file

Put the file beside the texture, with `.csskin.json` in place of `.dds`:

```text
Data\Textures\Actors\Character\BaseHumanFemale\BaseFemaleHead_n.dds
Data\Textures\Actors\Character\BaseHumanFemale\BaseFemaleHead_n.csskin.json
```

- The file beside the normal map wins over the file beside the diffuse map.
- Body and hands use the textures that the shape shows.
- The game builds a face texture for each character. A face therefore uses the texture set it starts from:
  the character's own, else the default of its race and sex.

## Write the file

```json
{
    "format": "CommunityShaders.SkinMaterial",
    "version": 1,
    "parameters": {
        "Roughness": 0.6,
        "Fuzz": 0.8
    },
    "textures": {
        "controls": "textures/mymod/femalehead_rfaos.dds",
        "wet": "",
        "detail": "textures/mymod/pores_n.dds",
        "thickness": "textures/mymod/femalehead_thickness.dds"
    }
}
```

Every parameter and texture is optional. What a file leaves out follows the Advanced Skin page.
A file with a fault is not used at all, and `FO4CommunityShaders.log` names the fault: an unknown name, a
value outside its range, or a path that is not a DDS file under `textures/`.

| Parameter | Range |
|---|---|
| `Roughness`, `SecondaryRoughness`, `SecondarySpecularStrength`, `ExtraEdgeRoughness` | 0 to 1 |
| `SpecularTextureMultiplier` | 0 to 10 |
| `Reflectance` | 0 to 0.1 |
| `BaseColorMultiplier` | 0 to 2 |
| `PhysicalMainRoughnessMultiplier`, `PhysicalSecondRoughnessMultiplier`, `PhysicalSpecularStrength` | 0 to 2, with a `controls` texture only |
| `Fuzz` | 0 to 2 |
| `FuzzRoughness` | 0.1 to 1 |
| `FuzzF0` | 0 to 0.5 |
| `TransmissionEnabled`, `DetailEnabled` | `true` or `false` |
| `Transmission`, `TransmissionDepth`, `SSSAmount`, `WetResponse` | 0 to 1 |
| `DetailStrength` | -2 to 2 |
| `DetailTiling` | 0.1 to 100 |
| `BodyTilingMultiplier` | 0.1 to 5 |

## Textures

Save them as linear, not sRGB. BC7 suits `controls` and `wet`; BC5 has only two channels and works for
`detail` alone.

| Texture | Channels |
|---|---|
| `controls` | Red roughness, green fuzz, blue ambient occlusion, alpha specular. It replaces the game's gloss map and `Reflectance` |
| `wet` | Red, green and blue a tangent normal for wet skin, alpha how much water stays |
| `detail` | Red and green a tiled normal, alpha its strength across the untiled texture. It replaces the shipped pores |
| `thickness` | Red how thin the skin is: white lets light through, black blocks it. Without it the three `Transmission` parameters do nothing |

Skyrim takes thickness from its own texture slot, which Fallout 4 lacks. Leave `thickness` out of a file
that Skyrim should load too, because Skyrim rejects the unknown name.

With the default `TransmissionDepth` of 0.2, only skin near pure white shows light. Raise it for gray maps.

## Edit in the game

Advanced Skin > Material Settings lists the files of characters seen this session. Changes show at once,
and Save writes the file. Reload reads all files again.
