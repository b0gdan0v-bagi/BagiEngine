# 3D: point and spot lights

- Version: 0.50.2
- Entry: local-lights
- Date: 2026-12-14
- Bump: patch

## Added
- `PointLightComponent` and `SpotLightComponent` (`BECore/Scene/Spatial/`): local lights in forward
  shading, at most 8 per object and 32 per picture, chosen per object by `LocalLightSelection`.
- Render counters `localLights`, `droppedLights` and `lightLimitedInstances` beside the draw counters;
  a point and a spot lamp in the cube scene.

## Changed
- `kMaxFrameConstantsBytes` grows from 256 to 2048 bytes for the frame block of the lights.
  Adapt: nothing, unless a backend of a game sized a buffer by the old value.
