# Tutorials: the side of the plate

- Version: 0.34.1
- Entry: tutorial-plate-side
- Date: 2026-12-03
- Bump: patch

## Added
- `TutorialStep::plate` (`plate="Above"` in the data; `TutorialPlateSide`: `Below`, the default, `Above`, `Right`, `Left`): the side of its target on which the plate of a step is tried first. The other sides are tried after it, so a step without it is laid out as before.
