# Engine: a hand Claude Code session builds outside the buildslots pool: no SessionStart hook buildslots.py session-env

- Version: 0.33.2
- Entry: engine-buildslots-session-hook
- Date: 2026-12-02
- Bump: patch

## Added
- `.claude/settings.json`: a SessionStart hook gives a Claude Code session started by hand the machine's pool of build jobs; it does nothing on a machine without the pool. Adapt: copy Mahjong's `.claude/settings.json` into the game (`NEW_GAME.md`).
