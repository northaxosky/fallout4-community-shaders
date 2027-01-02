# Light Limit Fix

Enable `[features.LightLimitFix] load = true` and the `bsdf_light`,
`df_tiled_lighting`, `effect` and `bswater` `[shader_ownership]` targets, then restart.

Place authoring files in `Data\F4SE\Plugins\FO4CommunityShaders\Lights\*.toml`.
The FO4 format replaces Skyrim's LIGH extension bits and repurposed spot fields;
see [deviations](../../docs/deviations/LightLimitFix.md).
Native form flags and attenuation coefficients are not changed.
Explicit opt-outs retain native attenuation and color.

`[features.LightLimitFix.settings] derive_unauthored_lights` (default
`false`, applies at next launch) set to `true` converts every light with no
authored falloff from its native falloff when it is created; `false` leaves those
lights native, so only authored lights are inverse-square.
A matching TOML entry, base form or reference, that sets `inverse_square`, `linear`,
`cutoff` or `size` is authoritative: omitted falloff fields take defaults with
intensity scale 1, and derived values are never merged with it.
The other fields apply on top of a derived light.
Derivation fills only `inverse_square`, `size` and an intensity scale
(equivalent to retuning LIGH fade). `size` makes the half-intensity distance
match the native curve's (clamped to 0.01 to just below 50, the sqrt(2) sentinel).
The scale then matches the d^2-weighted energy of the native curve out to its
radius with that size. Derived lights keep the native radius. Lights stay native
when the radial scalar is 0, native energy is not positive, or the radius is at
most 0.1.

```toml
[[lights]]
plugin = "MyLights.esp"
form_id = 0x800
inverse_square = true
linear = true
cutoff = 1.0
size = 1.41421356

[[references]]
plugin = "MyLights.esp"
form_id = 0x801
inverse_square = false
color = "#FFC080"
fade = 1.5
radius = 300.0
offset = [0.0, 0.0, 12.0]
```

`lights` identifies a LIGH base form; `references` identifies a placed reference.
`form_id` is a nonzero plugin-local ID, not a load-order-prefixed runtime ID.
Files merge in filename order; later supplied fields override earlier fields.
`CSEditor.toml` always loads last. The Lights page of the CS Editor writes only that file, and
its edits show at once.
Reference fields override their base form and inherit omitted fields.
Invalid types, unknown fields and nonfinite numbers reject the document.
Missing plugins and wrong-type forms are logged and ignored. A change made outside
the game requires a restart.

| Field | Default | Meaning |
|---|---|---|
| `inverse_square` | `false` | Opts this light into inverse-square falloff |
| `linear` | `false` | Per-light linear-color flag |
| `cutoff` | `1.0` | Clamped to 0.01-1; exactly 1 selects 0.05 for nonshadow lights or 0.022 for shadow lights |
| `size` | sqrt(2) | Source size in meters; values >= 50 select sqrt(2), then clamp to 0.01-50 |
| `color` | native | `"#RRGGBB"`; it also replaces external emittance |
| `fade` | native | Intensity, at least 0; flicker and pulse stay around it |
| `radius` | native | Game units, at least 0.1; ignored while the light is inverse-square |
| `offset` | none | `[x, y, z]` in game units along the light's own axes; `references` only |
| `shadow_depth_bias` | native (1) | Shadow lights only, at least 0; a higher value removes shadow stripes and moves the shadow away from its caster |
| `flags` | native | Any of `"negative"`, `"flicker"`, `"pulse"`, `"pulse_slow"`; replaces all four, `[]` clears them. Period and amplitudes come from the form |

`[features.LightLimitFix.settings] enable_local_shadows` (default `false`, applies live) lets
shadow-casting lights light effects and water with their own shadow. Each light's map is copied into
a cache slice after the engine renders it; a light is shadowed one frame after its first copy.
The setting also makes a flickering light cast its shadow from its rest position.
`local_shadow_slots` (4-64, default 16) caps cached lights, `local_shadow_resolution` is `"512"`,
`"1024"` (default) or `"2048"`, `local_shadow_samples` is `"1"`, `"4"` or `"8"`, and
`local_shadow_filter_scale` is 0.25-2. Shadow casters beyond the slot cap stay skipped.

Intensity is the native animated dimmer times 4, times the derived scale.
Spot cones, cookies, shadow tests, hemisphere/box masks and native gameplay
exclusions remain independent.
