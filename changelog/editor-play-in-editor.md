# Editor: Play and Stop, the game runs from the edited scenes and Stop brings them back

- Version: 0.32.0
- Entry: editor-play-in-editor
- Date: 2026-11-30
- Bump: minor

## Added
- `PlaySession` (`CoreManager::GetPlaySession()`): Play snapshots the edited scenes and starts the game from them, Stop drops what the game did and brings the scenes and the selection back; the toolbar, the Game menu and the commands drive it, with a time scale. Save is refused while the game plays. Adapt: nothing.
- The control methods `play`, `stop` and `set_time_scale`, and `status.playState` (`.claude/rules/control-editor-api.md`); the MCP bridge offers them. Adapt: nothing.

## Breaking
- An editor (`--editor`, `launch_game(editor=True)`) now starts in Edit: no game is active, and `get_state`, `perform_action`, `reset` and a game's editor commands answer `no_active_game` until `play`. A game in the Game run mode is unchanged. Adapt: a game's tool or test that drives an editor build over the control API calls `play` first.
