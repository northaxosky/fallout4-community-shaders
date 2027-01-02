# Subsurface Scattering

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Amount from diffuse alpha | Amount is 1 on skin, times [Advanced Skin](Skin.md)'s SSS strength while that is on | FO4 skin diffuse alpha is an alpha-test cutout, so it has no authored amount |
| Forced | Base profile when the race has `IsBeastRace` | Base when the race has the Ghoul, SuperMutant, SuperMutantBehemoth, Creature or Animal actor-type keyword; Human otherwise | FO4 has no `IsBeastRace` keyword |
| Forced | First-person meshes are drawn after the pass and never scattered | First-person skin keeps the stock ring blur and its first-person depth scale when the INI enables native SSS; the pass skips those pixels | FO4 draws first-person in the deferred pass with its own projection, so it would otherwise be scattered at the wrong scale |
| Forced | Octahedral normals and opaque albedo alpha | Native spherical normals are re-encoded and albedo alpha is 1 | FO4's alpha is a material scalar |
| Forced | Blur runs before SSGI in `DeferredCompositeCS` | The prepare pass rebuilds skin without SSGI, and the second composite adds SSGI after the blur. In separable mode, blur samples that land beside the skin still include SSGI | FO4 composes SSGI in the first composite, which the native screen-space reflections read before the blur runs |
| Divergence | No native skin blur | Replaces the native second-composite skin blur outside first person; it runs again when the feature is disabled or did not run that frame | Disabled must be stock |
| Forced | No native skin blur parameters | FO4's `[SSSSS]` INI parameters are ignored outside first person while enabled | The native blur they tune is replaced there |
| Forced | Scales `characterLightParams[2]` | Scales the rim and fill lanes | FO4's character light reads only those lanes |
| Divergence | Character lighting off by default | Enabling the feature turns FO4's default-on character light off until `EnableCharacterLighting` is set | Upstream default kept |
| Forced | Typed UAV load on the main color target | The feature stays inert on GPUs without typed UAV loads for R11G11B10 | Burley and the vertical pass read the target in place |
