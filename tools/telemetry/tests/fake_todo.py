"""The `show` and `add` of the todo CLI over a JSON file: `fake_todo.py STATE --actor A show|add ...`, the exit codes of the real one."""

import argparse
import json
import sys
from pathlib import Path


def main() -> int:
    state = Path(sys.argv[1])
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--actor", required=True)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("show").add_argument("id")
    add = commands.add_parser("add")
    add.add_argument("id")
    add.add_argument("--area", required=True)
    add.add_argument("--title", required=True)
    add.add_argument("--status", required=True)
    add.add_argument("--body-file", required=True)
    arguments = parser.parse_args(sys.argv[2:])
    store = json.loads(state.read_text(encoding="utf-8")) if state.is_file() else {"entries": {}, "broken": False}
    if store["broken"]:
        print("error: no connection", file=sys.stderr)
        return 1
    # An entry the token may not see: `show` answers as for a missing one, `add` finds it
    hidden = arguments.id in store.get("hidden", ())
    if arguments.command == "show":
        return 0 if arguments.id in store["entries"] else 2
    if arguments.id in store["entries"] or hidden:
        return 2
    body = sys.stdin.read() if arguments.body_file == "-" else Path(arguments.body_file).read_text(encoding="utf-8")
    store["entries"][arguments.id] = {"actor": arguments.actor, "area": arguments.area, "title": arguments.title,
                                      "status": arguments.status, "body": body}
    state.write_text(json.dumps(store), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
