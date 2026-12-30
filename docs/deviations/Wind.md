# Wind

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Only grass that Grass Optimizations draws and Tree Wind's trees follow the shared wind; near trees keep the weather's direction | Grass, near trees, cables and their shadows all turn with the shared wind | The engine feeds every plant shader from one wind angle |
| Forced | The snow flag marks snowstorms | The same flag marks the dust and radiation storms of the Glowing Sea, so they get the snowstorm shifts | FO4 has no snow and reuses the flag |
| Divergence | A weather wind of 0.15 counts as calm and 0.6 as a storm | 0.7 is calm and 1.0 a storm | FO4's clear weathers blow at 0.47 to 0.60, so upstream's range would make clear days up to 100% stormy |
| Divergence | With `Enabled` off, gusts still come at the default rate | With the feature off, the game's own wind returns | One switch turns the whole page off |
| Superseded | `PrecipitationGust` pushes rain and snow | | Real Rain drives rain with its own gusts |
