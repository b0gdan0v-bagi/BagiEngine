#!/bin/sh
# SessionStart hook of Claude Code: gives the session's Bash tool the machine's pool of build jobs (tools/todo/buildslots.py
# session-env, which writes into CLAUDE_ENV_FILE). The line of .claude/settings.json, the same in the engine and in a game,
# runs it as `sh <this file>` (no executable bit needed); it takes the engine's root from its own place, not from the project's.
# Contract: prints nothing (stdout of this hook goes into the session's context) and exits 0 whatever fails: the pool is optional.
# The pool's state file is asked for first, so a machine without the pool starts no python and no loader.

exec >/dev/null 2>&1 </dev/null

[ -f "$HOME/.claude/todo/buildslots/state.json" ] || exit 0

engine=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd) || exit 0
# The loader finds the settings of the checkout (.env) from the working folder
cd "${CLAUDE_PROJECT_DIR:-$engine}" || exit 0

for python in "$engine/.venv/Scripts/python.exe" "$engine/.venv/bin/python3" python3 python; do
    # A python on PATH may be a stub that only fails (the Microsoft Store alias of Windows)
    if "$python" -c ""; then
        "$python" "$engine/tools/todo/buildslots.py" session-env
        break
    fi
done
exit 0
