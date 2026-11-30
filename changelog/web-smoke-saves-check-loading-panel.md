# Web smoke: the saves check fails on a slow page because the loading panel over the canvas counts as the game's first frame

- Version: 0.31.21
- Entry: web-smoke-saves-check-loading-panel
- Date: 2026-11-30
- Bump: patch

## Changed
- `tools/web/tests/web_smoke.py` judges a game's first frame only once the module runs (`Module.calledRun`) and the page's shell panels are hidden, so the saves checks no longer read the saves too early on a page that loads slowly (the web editor page). Adapt: nothing; a page whose saves really break still fails.
