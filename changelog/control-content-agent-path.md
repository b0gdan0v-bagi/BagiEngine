# Agents: no MCP tools, skill or hook steer a model from hand edits of content XML to the control API

- Version: 0.45.4
- Entry: control-content-agent-path
- Date: 2026-12-09
- Bump: patch

## Added
- `tools/control/bagi_mcp.py` has 31 MCP tools over the existing control methods: the scene (node, component, list, snapshot, put, undo, edit group, pick, save), the documents (`doc_*`), validation and reflection. Adapt: nothing; a game's MCP config already starts `bagi_mcp.py`.
- The skill `content-edit` and the PreToolUse hook `.claude/hooks/bagi-content-guard.py`, which warns (never refuses) when a model writes a content XML by hand. Adapt: link `.claude/skills/content-edit` to `../../engine/.claude/skills/content-edit` and add the `PreToolUse` block of the engine's `.claude/settings.json` to the game's (`NEW_GAME.md`).
