# Web: a game's own web/config, and an icon in the tab

- Version: 0.34.10
- Entry: web-game-config-favicon
- Date: 2026-12-03
- Bump: patch

## Added
- A game's `web/config/` goes into its page over the engine's, whole files, as `mobile/config/` does on a phone: the place for a page's `clearColor` and `<framePacing mode="OnDemand"/>`, which the engine's `ApplicationConfig.xml` for pages hid. A game without the folder gets the page it had.
- The page links an icon for its tab, the game's largest one or a generated one.
- `web_smoke.py --on-demand`: a page that draws on demand rests, and wakes on a click, a resize and a tab that comes back.

## Changed
- `web_smoke.py` no longer lets a failed request for `favicon.ico` through.
- `--exclude-scene` of the web export refuses a game that has `web/config/SceneConfig.xml`.
