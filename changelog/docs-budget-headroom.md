# 24 nested CLAUDE.md files at the doc budget limit: cut each by ~50 % (filler that describes everything) and split detail into subfolder docs

- Version: 0.53.6
- Entry: docs-budget-headroom
- Date: 2026-12-18
- Bump: patch

## Changed
- The nested `CLAUDE.md` files that sat at the 20000 limit are cut to their contracts, with detail moved to subfolder docs and rules; the `tools/list` text of the editor's MCP (`assets/mcp/editor.json`) is cut to about 20 KB and `kToolsListBudget` is lowered to match. Adapt: a game's own nested docs are unaffected; a game that quotes a heading of an engine doc re-checks it with `BagiGuideCheck`.
