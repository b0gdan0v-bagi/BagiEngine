# Engine: a game cannot tell that its window is hidden (--hidden-window): IMainWindow answers only IsHeadless

- Version: 0.34.12
- Entry: window-hidden-query
- Date: 2026-12-03
- Bump: patch

## Added
- `IMainWindow::IsHidden()`: true for a real window that the run started hidden (`--hidden-window`), false by default, for a headless window (`IsHeadless()` answers that one) and for a window the person hides or minimises later. Adapt: a game that saves in `Stop()` may refuse a hidden window too, so a benchmark run does not write the player's save.
