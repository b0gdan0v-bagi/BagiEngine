# The demo opens on a mahjong room made in Blender; a blended glTF material writes no depth

- Version: 0.53.9
- Entry: demo-showcase-mahjong-room
- Date: 2026-12-18
- Bump: patch

## Changed
- A glTF material with `alphaMode BLEND` imports with `depthWrite` false, so it keeps list order after the opaque ones and two see-through surfaces no longer cut each other along a hard edge. Adapt: a game whose blended model relied on its own depth (a see-through surface hiding what is drawn after it) sets the material's `depthWrite` again or makes it opaque or masked.
- BagiDemo's first scene `DemoShowcase` is a dim room where four people play mahjong under a lamp, one on a phone and two sharing a hookah, with the camera circling the table; the island, its models and `make_showcase_models.py` are gone. Adapt: nothing; a game that copied the island's models keeps its copies.
