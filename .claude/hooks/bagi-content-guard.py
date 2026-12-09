#!/usr/bin/env python3
"""PreToolUse hook of Claude Code: warns a model that writes a content XML by hand.

Content (scene, node files, screens, configs, the sprite library: an .xml under a `config` or `assets` folder of the engine
or of a game) is changed through the control API, the skill `content-edit`; a change of what a file may say is a step of
tools/migrate. The line of .claude/settings.json, the same in the engine and in a game, runs this script for Write, Edit and
MultiEdit (the engine's copy first, then the game's own).

Contract: reads the hook's JSON from stdin; for a content file prints one JSON object whose `additionalContext` reaches the
model, otherwise prints nothing. Exits 0 whatever happens, a malformed input included. It warns and never blocks, because a
hand edit stays right for what the API cannot do (a new file, a comment): the reply then says so. To block, print
`permissionDecision: "deny"` with a reason instead.
Not seen: a write through Bash (`sed -i`, a redirect, a script): the hook looks at the file tools only.
"""

import json
import sys

TOOLS = ("Write", "Edit", "MultiEdit")
CONTENT_FOLDERS = ("config", "assets")
# Hand-written test fixtures, vendored code, build output and the repository's tooling are not content
EXCLUDED_SEGMENTS = ("build", "external", ".venv", ".git", "fixtures", "tests", "changelog", ".claude")

WARNING = (
    "{path} is a content file. Change it through the control API (skill `content-edit`: launch_game(editor=True), "
    "edit_begin, scene_set / doc_set, content_validate, edit_commit, scene_save / doc_save); a change of what a content "
    "file may say is a step of tools/migrate. Edit the XML by hand only for what the API cannot do (a new file, a "
    "comment), and say so in the reply with the reason."
)


def is_content_file(path: str) -> bool:
    segments = [segment.lower() for segment in path.replace("\\", "/").split("/") if segment]
    if not segments or not segments[-1].endswith(".xml"):
        return False
    folders = segments[:-1]
    return any(s in CONTENT_FOLDERS for s in folders) and not any(s in EXCLUDED_SEGMENTS for s in folders)


def main() -> None:
    try:
        payload = json.loads(sys.stdin.read())
        path = payload["tool_input"]["file_path"]
        if payload["tool_name"] in TOOLS and isinstance(path, str) and is_content_file(path):
            print(json.dumps({"hookSpecificOutput": {"hookEventName": "PreToolUse",
                                                     "additionalContext": WARNING.format(path=path)}}))
    except Exception:  # the hook only helps: whatever fails, the tool goes on unwarned
        pass


if __name__ == "__main__":
    main()
    sys.exit(0)
