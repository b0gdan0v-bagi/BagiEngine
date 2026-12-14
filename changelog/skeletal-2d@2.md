# 2D skeletal animation: Spine and glTF importers, a sample puppet (slices 4-6 of 6)

- Version: 0.50.3
- Entry: skeletal-2d
- Merge: 2
- Date: 2026-12-14
- Bump: patch

## Added
- `tools/skeleton`: importers from Spine JSON (bones, slots, region and mesh attachments, weights,
  linked meshes, clips, curves, draw order, events) and from Blender / glTF `.glb` (bones, meshes, slots,
  skins, sprites, clips, events) into `*.skeleton.xml`, with one CLI.
- A sample skeleton (the puppet, its atlas and sprite entries), its example scene and a guide page.
