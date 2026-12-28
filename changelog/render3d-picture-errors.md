# 3D picture: a bright highlight, the seam of the environment, flattened meshes and materials with cull="Front"

- Version: 1.87.2
- Entry: render3d-picture-errors
- Date: 2026-12-27
- Bump: patch

## Changed
- 3D: a very bright highlight no longer turns into black or broken pixels in the HDR steps (bloom, tonemap, depth of field, motion blur, reflections) on a driver whose half floats overflow to an infinity.
- 3D: the environment has no seam where the left and right edges of its picture meet.
- 3D: a mesh flattened to zero thickness along an axis is lit without undefined values.
- 3D: a material with `cull="Front"` casts its shadow, and takes part in the ambient occlusion and the motion vectors, with the faces the picture shows.
- Experimental: `InstanceBatch::doubleSided` and `MotionBatch::doubleSided` are now `cull`, a `CullMode`: compare it with `CullMode::None` where the flag was read.
