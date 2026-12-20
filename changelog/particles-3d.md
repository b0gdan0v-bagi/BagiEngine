# Particles: no 3D particle effects; smoke, sparks and dust in a 3D scene have to be faked with animated meshes

- Version: 0.59.5
- Entry: particles-3d
- Date: 2026-12-20
- Bump: patch

## Added
- `ParticleEmitter3DComponent`: a `ParticleEffect` played in a 3D scene as camera-facing billboards, lit or unlit,
  faded into fog, sorted with translucent meshes. Animation clips can drive it.
- `Scene3D::billboardGroups` for drawing billboards through `Renderer3D`.

## Changed
- The shared part of the 2D emitter moved to `ParticleEmitterBaseComponent`; `ResolveParticleTarget` answers the base
  class.
