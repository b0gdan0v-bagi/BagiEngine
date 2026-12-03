# Engine: the build-pool SessionStart hook reaches a game only as a hand-copied .claude/settings.json; Chess has none

- Version: 0.35.0
- Entry: engine-session-hook-shared
- Date: 2026-12-03
- Bump: minor

## Added
- `.claude/hooks/bagi-session-start.sh`: the logic of the SessionStart hook that gives a hand Claude Code session the machine's pool of build jobs. It comes to a game with `engine/`.
- `CI/scripts/check_session_hook.py` and the ctest `BagiSessionHookCheck` (label `extended`, so `<p>-all` only): names a checkout whose `.claude/settings.json` lacks the hook or still calls the pool by itself; a checkout without a Claude Code setup skips it.

## Breaking
- The SessionStart entry of `.claude/settings.json` is one line, the same in the engine and in a game, that runs the script; `BagiSessionHookCheck` fails the full run of a game that has no entry or an old copy of the command (the old copy itself keeps working). Adapt: replace the SessionStart entry of the game's `.claude/settings.json` with the one of `engine/.claude/settings.json` (`cp engine/.claude/settings.json .claude/settings.json` when the game has no settings of its own).
