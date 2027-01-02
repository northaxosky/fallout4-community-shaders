---
name: engine-camera-transforms
description: Use for FO4 world-position reconstruction, camera basis or origin, and previous-frame camera data.
---

# Engine camera transforms

The plugin snapshots the world camera once per frame and validates it. Every world-camera matrix
and origin comes from that snapshot. The engine's camera cache holds several cameras, and the
plugin trusts its world entry only at the deferred prepass.

## Sources

- `src\Render\FrameBuffer.h` holds `WorldCameraRecord`, the snapshot accessor and the origin,
  basis, projection and depth helpers.
- `src\Render\FrameBuffer.cpp` captures the record before and after the deferred prepass and
  validates it.
- `Common\FrameBuffer.hlsli` in `extern\community-shaders-shared` holds the shader-side helpers.

## C++

- Read the snapshot with `cs::engine::GetCapturedWorldCameraRecord(frame)`. Skip the pass when it
  returns empty.
- The call without a frame returns the newest capture, which is empty when that capture failed.
  Telemetry and diagnostics use it.
- `SkyReflectionCube.cpp` runs before this frame's capture. Center the cube on the drawn sky
  (`sky->root->world.translate`). The previous camera shifts cloud shadows as the player moves.
- Source comments in `FrameBuffer.cpp` mark the engine cache valid from `MainRenderSetup` to
  `DeferredPrePass`. The plugin captures at the prepass hooks, and a later pass reads the snapshot.
- A field seen in one pass can hold other data in another pass. Confirm each pass in a capture.
- Use `CameraWorldOrigin()`, `CameraPreviousWorldOrigin()`, `GetCameraWorldBasis()`,
  `GetWorldSceneProjection()` and `GetCameraDepthParameters()`. Each one encodes a row, column
  or origin convention.
- FO4 render space is world minus `PosAdjust`. `CameraWorldOrigin()` adds `PosAdjust` back.
- A world position is `dot(row.xyz, v) + row.w + PosAdjust` for each `ViewToWorld` row. A
  direction is `dot(row.xyz, v)` alone.
- `ViewToWorld[2].xyz` is world up written in view space. The world-space camera axes are the
  columns, which `GetCameraWorldBasis()` returns.

## Shaders

- The plugin's FrameBuffer binds at b4 (`FRAMEBUFFER_REGISTER`) for the vertex, pixel and compute
  stages.
- The engine binds a different buffer at b12 in each pass. b12 never holds this camera data.
- A compute shader reads the FrameBuffer at b4 directly, as `PrepareCaptureCS.hlsl` in
  Dynamic Cubemaps does.
- Slots b4 to b7 hold the shared buffers, and `ComputeScope` rebinds them when it ends.
  `src\Render\SubstrateSlots.h` lists every reserved slot.
- A feature's own compute constants stay off b4 to b7. A pass that must replace one restores it,
  as Terrain Shadows does with b6.
- The plugin writes b4 at the deferred prepass hooks. A pass that runs before the prepass reads
  the previous frame's camera.
- `FrameBuffer::ViewToWorld(viewPosition)` returns a position relative to `PosAdjust`. Add
  `FrameBuffer::CameraPosAdjust.xyz` for an absolute world position.
- `FrameBuffer::ViewToWorld(direction, false)` transforms a direction and adds no translation.

## Verification

- Check the `frame_buffer` telemetry fields `camera_record_valid`, `record_pos_adjust` and
  `record_prev_pos_adjust`.
- A telemetry dump adds `camera_origin` and the three `camera_view_to_world_row*` rows beside
  `player_position`.
- Turn and walk in one scene. The effect must stay fixed to the world under rotation and under
  translation.
- Compare a suspect origin with the player position. A stable value far from the player means the
  wrong camera or the wrong draw anchor.
