# A control run nobody sees quits after 30 minutes with no client

- Version: 0.42.0
- Entry: control-orphan-exit
- Date: 2026-12-07
- Bump: minor

## Added
- `--idle-exit=SECONDS`: a run quits, with a log line and its exit code unchanged, after this long with no use of the control API (no client connected, no deferred call pending, nothing new in the activity journal); `0` keeps it running (`ControlIdleExit`, `.claude/rules/control-startup.md`). Adapt: nothing.

## Breaking
- A run nobody sees (headless by flag or attribute, or `--hidden-window`) without `--idle-exit` now quits after 30 minutes with no client, so a game whose launcher is gone does not stay; a visible window keeps no limit. Adapt: a game's own long unattended headless run passes `--idle-exit=0`.
