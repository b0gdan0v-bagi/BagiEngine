# Memory that was kept for good: text in transitions, dropped resources, post targets, Vulkan geometry

- Version: 1.88.3
- Entry: memory-never-given-back-mac
- Date: 2026-12-28
- Bump: patch

## Changed
- UI: a text keeps its resting size while a show or hide transition scales it, so a transition no longer makes a glyph atlas for every size on the way; the glyphs are stretched while it runs.
- Resources: a trim of the cache, on low memory or over the budget, also drops what only the dropped resources held, such as the textures of a material.
- 3D: a camera whose tonemap is switched off gives back the targets of the post steps.
- Vulkan: the geometry memory of a frame grows in power-of-two steps, and the smaller buffers a growth replaced are freed.
