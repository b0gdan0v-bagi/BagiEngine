# Sound levels, themes, Back and round shapes without C++

- Version: 1.20.0
- Entry: script-app-controls
- Date: 2026-12-24
- Bump: minor

## Added
- `bagi.audio` and `bagi.theme`: a script reads and sets the levels of the mixer and the UI theme. Bindings do the same with `ui.SetVolume`, `ui.SetMuted` and `ui.SetTheme`, and read the levels and the theme as fields of `ui`.
- `InputEvents::BackEvent`: scripts and bindings hear Back and take it (`AppLifecycle::TakeBack`, `ui.TakeBack`). `AppLifecycle::AddBackGuard` adds a handler that is asked only when nobody took the press.
- A script reads and writes a UI colour whole, as a colour text or a colour value.
- `QuadRendererComponent` has a `shape`: `Ellipse` draws an anti-aliased ellipse without a texture.
- Guide recipes for sound, themes and Back, with a settings screen.
