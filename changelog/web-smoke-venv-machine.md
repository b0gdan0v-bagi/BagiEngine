# The browser smoke's Playwright venv is installed once per machine, with its version pinned

- Version: 0.44.2
- Entry: web-smoke-venv-machine
- Date: 2026-12-08
- Bump: patch

## Changed
- `python CI/scripts/setup_web_venv.py` makes the Playwright venv of the browser smoke in `~/.cache/bagi-web-venv/<version>` (Windows `%LOCALAPPDATA%\bagi-web-venv\<version>`) with the pinned `PLAYWRIGHT_VERSION` and the Chromium it names, through uv on Python 3.12 when uv is on PATH; a lock lets two runs take turns, `--check`, `--where` and `--python` answer without a change. `tools/web/web_target.py --smoke` runs it before the build when the venv is missing, and `web_game.py` restarts under it; the `build/web-venv` of a checkout is no longer read. Adapt: delete `build/web-venv` (and `engine/build/web-venv`) of every checkout; a game's own docs or scripts that name that folder take `$(python engine/CI/scripts/setup_web_venv.py --python)`.
