# Screen Space Shadows

| Kind | Upstream | FO4 | Why |
|---|---|---|---|
| Forced | Scene depth with its matching ViewProjection | Bend reads canonical R32_FLOAT depth; first person casts but never receives SSS | Native world and near depth use different projections |
| Forced | First-person materials never receive SSS because `deferredPass` is cleared first | Receiver gate returns 1 for raw depth `<= 0.01` | FO4 lights world and first person in shared deferred passes |
| Forced | Direct and transmission visibility separated by facing | Directional split families apply x to the native shadow term when front-facing and y to back-facing wrap/transmission | DFLight combines direct and transmission before the shared shadow, which already carries x |
| Forced | Every clustered light under radius 768 may cast local contact shadows | Cone lights and negative lights are left out | The trace weighs neither a cone nor a negative intensity |
| Forced | Local contact face term uses mesh derivatives | The face comes from canonical depth | Deferred light passes have no mesh |
| Forced | Alpha-tested materials skip the local contact visibility | Only hair skips it, and hair also skips the face term | The G-buffer keeps no other alpha-test flag |
| Forced | Grass takes local contact visibility without the face term | Grass takes both | The G-buffer has no grass class |
| N/A | `DistantTree` billboards take 80 percent of the contact shadow | | No FO4 archive ships billboard tree LOD; distant trees are object LOD meshes, which upstream also shadows at full strength |
