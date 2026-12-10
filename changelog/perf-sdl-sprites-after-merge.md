# Perf: the SDL sprite benchmarks are about 27 % slower since games/match3 and games/mahjong met on main (mipmaps suspected)

- Version: 0.45.25
- Entry: perf-sdl-sprites-after-merge
- Date: 2026-12-10
- Bump: patch

## Added
- `MipChain::ChooseTriangleLevel()`: the level `ChooseLevel(TexelsPerPixel(...))` gives, but a triangle clearly on level 0 costs no square roots and a one-level picture no arithmetic; for a backend that chooses per triangle. Adapt: nothing; a game's own backend may use it.

## Changed
- SDL backend: a textured draw sets a level's blend mode and modulation only when they change (`SDLMipTextures::ApplyState()` / `ApplyBlend()`; each SDL setter is a locked lookup), and per-triangle level choice uses `ChooseTriangleLevel()`. `stress-sprites` 0.68 → 0.35 ms per frame (p50) on the SDL renderer, draw calls and texture switches unchanged. Adapt: code that sets an SDL texture's blend or modulation itself goes through those two calls, or the cached state lies.
