# Skill deploy-editor: a game's page, and a check by a Google model before the upload

- Version: 0.34.7
- Entry: deploy-skill-outside-check
- Date: 2026-12-03
- Bump: patch

## Changed
- The skill `deploy-editor` takes every target of `web/targets.json`, a game's own page on Railway too, and before the upload offers to have the page checked by a Google model (Antigravity): it builds and serves the package locally, gives the task to paste and judges the findings. A game that wants it links `.claude/skills/deploy-editor`.
