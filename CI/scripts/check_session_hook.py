#!/usr/bin/env python3
"""Holds the .claude/settings.json of a checkout to the engine's SessionStart hook.

The hook's logic is .claude/hooks/bagi-session-start.sh of the engine; a checkout copies only the entry of the engine's
.claude/settings.json that runs it. This check names a checkout that lacks that entry or still holds a command that calls
the job pool by itself.

    python3 CI/scripts/check_session_hook.py                          (the engine)
    python3 engine/CI/scripts/check_session_hook.py --root .          (an app)

Exit code 0 when the settings hold the entry, 1 with one line per problem and the block to put there, 77 when the checkout
has no Claude Code setup. It reads files only. Standard library only.

The tests of the hook and of this check: `.venv/bin/python -m pytest CI/scripts/tests/test_check_session_hook.py`.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
SETTINGS = Path(".claude") / "settings.json"
CLAUDE_SETUP = (SETTINGS, Path(".claude") / "skills", Path(".claude") / "agents", Path(".claude") / "rules")
EVENT = "SessionStart"
HOOK_SCRIPT = "bagi-session-start.sh"
# Only the hook script calls the pool: a command of the settings that does is an inline copy of its logic
INLINE_MARK = "buildslots.py"
EXIT_OK, EXIT_PROBLEMS, EXIT_NO_SETUP = 0, 1, 77


def read_hooks(path: Path) -> list[tuple[str, str | None, dict]]:
    """(event, matcher, hook) of every hook of a settings file; raises OSError or ValueError when it cannot be read."""
    settings = json.loads(path.read_text(encoding="utf-8"))
    found = []
    events = settings.get("hooks") if isinstance(settings, dict) else None
    for event, groups in (events.items() if isinstance(events, dict) else ()):
        for group in (groups if isinstance(groups, list) else ()):
            hooks = group.get("hooks") if isinstance(group, dict) else None
            for hook in (hooks if isinstance(hooks, list) else ()):
                if isinstance(hook, dict):
                    found.append((event, group.get("matcher"), hook))
    return found


def reference_hooks() -> list[tuple[str | None, dict]]:
    """(matcher, hook) of the engine's own SessionStart hooks that run the script."""
    return [(matcher, hook) for event, matcher, hook in read_hooks(ENGINE / SETTINGS)
            if event == EVENT and HOOK_SCRIPT in str(hook.get("command", ""))]


def problems_of(path: Path, reference: list[tuple[str | None, dict]]) -> list[str]:
    try:
        hooks = read_hooks(path)
    except FileNotFoundError:
        return [f"{path}: no such file"]
    except (OSError, ValueError) as error:
        return [f"{path}: cannot be read as JSON: {error}"]
    present = [(matcher, hook) for event, matcher, hook in hooks if event == EVENT]
    problems = [f'{path}: lacks the engine\'s {EVENT} hook under the matcher "{matcher}"'
                for matcher, hook in reference if (matcher, hook) not in present]
    problems += [f"{path}: a {event} hook still calls {INLINE_MARK} itself: remove it"
                 for event, _, hook in hooks if INLINE_MARK in str(hook.get("command", ""))]
    return problems


def block_of(reference: list[tuple[str | None, dict]]) -> str:
    groups = [{"matcher": matcher, "hooks": [hook]} for matcher, hook in reference]
    return json.dumps({"hooks": {EVENT: groups}}, indent=2)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=str(ENGINE), help="the checkout whose settings are checked (default: the engine)")
    args = parser.parse_args(argv)

    root = Path(args.root).resolve()
    if not any((root / part).exists() for part in CLAUDE_SETUP):
        print(f"{root}: no Claude Code setup, nothing to check")
        return EXIT_NO_SETUP

    try:
        reference = reference_hooks()
    except (OSError, ValueError) as error:
        print(f"{ENGINE / SETTINGS}: cannot be read as JSON: {error}", file=sys.stderr)
        return EXIT_PROBLEMS
    if not reference:
        print(f"{ENGINE / SETTINGS}: the engine's reference holds no {EVENT} hook that runs {HOOK_SCRIPT}", file=sys.stderr)
        return EXIT_PROBLEMS

    problems = problems_of(root / SETTINGS, reference)
    if not problems:
        return EXIT_OK
    for problem in problems:
        print(problem, file=sys.stderr)
    print(f"\nPut this into {root / SETTINGS}:\n{block_of(reference)}\n\n"
          "An app with no settings of its own: cp engine/.claude/settings.json .claude/settings.json", file=sys.stderr)
    return EXIT_PROBLEMS


if __name__ == "__main__":
    sys.exit(main())
