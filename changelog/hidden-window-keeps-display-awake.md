# A hidden window and an offscreen renderer keep the display awake

- Version: 1.62.1
- Entry: hidden-window-keeps-display-awake
- Date: 2026-12-26
- Bump: patch

## Changed
- An app started with `--hidden-window`, and an offscreen SDL GPU or WebGL renderer that starts SDL's video itself, let the display sleep; `Device::SetKeepScreenOn(true)` has no effect in a hidden window. A visible window keeps the display on as before.
