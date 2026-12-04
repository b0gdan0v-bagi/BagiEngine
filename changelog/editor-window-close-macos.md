# Editor: the window's close button does nothing on macOS (BagiStress without the editor closes)

- Version: 0.36.3
- Entry: editor-window-close-macos
- Date: 2026-12-04
- Bump: patch

## Added
- `IMainWindow::GetWindowId()`: the id the window events of the main window carry (SDL's window id), 0 by default, so a test window needs no change.

## Changed
- A close request of the main window emits `QuitEvent`, so the close button quits the editor also while a panel is a window of its own. Closing such a panel's window does not quit. Adapt: nothing to do in a game.
