# The demo's web job runs the browser smoke before its page goes anywhere

- Version: 0.42.8
- Entry: web-ci-deploy
- Date: 2026-12-08
- Bump: patch

## Added
- `tools/web/web_target.py --smoke`: the packaged page passes `tests/web_smoke.py` under the main checkout's Playwright venv (`build/web-venv`) before the tar is written; a failed or skipped smoke leaves no tar.
- A target of `web/targets.json` may carry `"smoke": {"expect": [...], "allow": [...], "click": bool}`: the console lines the page must and may print, and whether check 3 clicks.
- `web_smoke.py --no-click-check` leaves check 3 out for a page that moves by itself.

## Changed
- The engine demo's web job in `pipelines.toml` runs with `--smoke`. Adapt: a game's web job adds `--smoke` and a `"smoke"` object to its target to get the same check.
