# Editor MCP: an agent making a 2D game in a new project cannot add a sprite, set a physics vector or find pause

- Version: 0.55.0
- Entry: editor-mcp-new-project-gaps
- Date: 2026-12-19
- Bump: minor

## Added
- The MCP tool `asset_delete` removes a file of the game that nothing uses.
- `ConfigManager::CreateConfig()` makes a config that has no file yet.

## Changed
- The first save of the sprite library creates `config/TextureLibrary.xml`, so a new project can add sprites.
- A physics vector can be written whole from a script, and the schema shows it as a math value.
- `script_log` without `mark` answers the newest lines only.
- `ui_click` says that an element has no area; a particle emitter without a transform is reported.
- The agent guide names `game.pause` and where a click point comes from.
