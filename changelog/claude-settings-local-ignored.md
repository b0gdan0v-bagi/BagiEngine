# Claude settings: shared permissions in settings.json, settings.local.json personal and git-ignored

- Version: 0.52.1
- Entry: claude-settings-local-ignored
- Date: 2026-12-16
- Bump: patch

## Changed
- The loop's allows and the deny of `git push` move from `.claude/settings.local.json` to the tracked
  `.claude/settings.json`; `settings.local.json` is no longer tracked and is git-ignored, so a personal change
  (an approved `.mcp.json` server) no longer dirties the tree. A pull removes the tracked copy on other PCs.
  Adapt: a game that carried its own permissions in a tracked `settings.local.json` moves them the same way.
