# Editor MCP: simple assets, saves of a test run and a paused Play

- Version: 1.23.0
- Entry: editor-mcp-exam-gaps-2
- Date: 2026-12-24
- Bump: minor

## Added
- A Play or an app that an agent starts keeps `bagi.store` values of its own and leaves the person's saves alone (`ScriptStoreSide`, the start flag `--test-values`).
- `play` takes `paused` to start held or to release the pause, and `play` and `step` say whether the game is held.
- `asset_make`, and the New menu of the Asset Browser: simple shapes and simple sounds without an outside tool.
- `script_write` takes `old` to replace one piece of a script.
- The editor's MCP server serves `frame_stats`, `script_profile` and `audio_set`.
- `scene_get` reads one struct of a component, and `describe_type` names the members of a math value.

## Changed
- Experimental: `script_guide` without a type answers only the index; the prose is in the guide topic `scripts`.
- A control call that is refused no longer counts as an error of the app in the log.
- An `AudioSourceComponent` plays the same action at most once a frame.
