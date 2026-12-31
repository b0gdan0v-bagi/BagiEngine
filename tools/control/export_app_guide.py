#!/usr/bin/env python3
"""Writes <APP_ROOT>/assets/mcp/app.json, the app's own guide, which the editor's MCP server serves beside the engine's, from the topics
<APP_ROOT>/mcp/guide/<topic>.md.

    python3 tools/control/export_app_guide.py --root <APP_ROOT> [--check]

A topic file is `# <summary>`, text, then at least one `## ` recipe, each with a `<!-- keywords: a, b, c -->` line under its heading. `--check` writes
nothing: exit 1 when app.json is not what would be written. Exit 1, with or without it, for an app.json whose topics are all gone; exit 3, with
nothing written, for a source that is refused. The standard library only. The server checks the bounds again (McpAppGuide.h): change both.
"""

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

CONTROL_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(CONTROL_DIR))

import bagi_guide  # noqa: E402
import export_mcp  # noqa: E402

SOURCE_DIR = Path("mcp") / "guide"
OUTPUT_FILE = Path("assets") / "mcp" / "app.json"
FORMAT = 1

# The topic of `guide` that is the card of the program, put together by the server
RESERVED_TOPIC = "app"
MAX_TOPICS = 16
MAX_SUMMARY_BYTES = 100
MAX_TOPIC_BYTES = 16 * 1024
MAX_FILE_BYTES = 128 * 1024

_TOPIC_NAME = re.compile(r"[a-z][a-z0-9_]*")
_SUMMARY_MARK = "# "

EXIT_FRESH = 0
EXIT_STALE = 1
EXIT_BAD_ARGUMENT = 2
EXIT_BAD_TEXT = 3


class GuideFaults(Exception):
    """Every reason the sources are refused, a line each."""

    def __init__(self, faults: list[str]) -> None:
        super().__init__("\n".join(faults))
        self.faults = faults


def sources(root: Path) -> list[Path]:
    """The topic files of the app at @p root, by name; a hidden file is none."""
    return sorted(path for path in (root / SOURCE_DIR).glob("*.md") if not path.name.startswith("."))


def engine_names() -> tuple[set[str], set[str]]:
    """The topics and the tools of the editor's server, from the committed table it serves."""
    table = json.loads(export_mcp.OUTPUT.read_text(encoding="utf-8"))
    return set(table["guide"]), {tool["name"] for tool in table["tools"]}


def build(root: Path) -> dict[str, Any] | None:
    """The content of app.json, None for an app with no topic. Raises GuideFaults."""
    files = sources(root)
    if not files:
        return None
    engine_topics, tools = engine_names()
    faults: list[str] = []
    if len(files) > MAX_TOPICS:
        faults.append(f"{len(files)} topics, the limit is {MAX_TOPICS}")
    topics: list[dict[str, str]] = []
    recipes: list[dict[str, Any]] = []
    for path in files:
        name = path.stem
        place = (SOURCE_DIR / path.name).as_posix()
        if not _TOPIC_NAME.fullmatch(name):
            faults.append(f"{place}: a topic name is [a-z][a-z0-9_]*")
        if name == RESERVED_TOPIC or name in engine_topics:
            faults.append(f"{place}: the editor's own server has a topic '{name}' already")
        try:
            source = path.read_text(encoding="utf-8-sig").strip()
        except UnicodeDecodeError:
            faults.append(f"{place}: not UTF-8")
            continue
        heading = source.split("\n", 1)[0]
        summary = heading.removeprefix(_SUMMARY_MARK).strip() if heading.startswith(_SUMMARY_MARK) else ""
        if not summary:
            faults.append(f"{place}: the first line is `# <summary>`")
        elif len(summary.encode("utf-8")) > MAX_SUMMARY_BYTES:
            faults.append(f"{place}: the summary is over {MAX_SUMMARY_BYTES} bytes")
        text = bagi_guide.without_keywords(source) + "\n"
        if len(text.encode("utf-8")) > MAX_TOPIC_BYTES:
            faults.append(f"{place}: the topic is over {MAX_TOPIC_BYTES} bytes")
        found = bagi_guide.recipes_of(name, source)
        if not found:
            faults.append(f"{place}: no recipe (a `## ` section)")
        for item in found:
            if not item.recipe or item.recipe.startswith("-"):
                faults.append(f"{place}: the heading '{item.title}' has no letter or digit of ASCII to name the recipe by")
            faults.extend(f"{place}: {fault}" for fault in bagi_guide.recipe_bound_faults(item))
        unknown = sorted(set(bagi_guide.CALL.findall(text)) - tools)
        if unknown:
            faults.append(f"{place}: the editor's own server has no tool {', '.join(f'{call}()' for call in unknown)}")
        topics.append({"topic": name, "summary": summary, "text": text})
        recipes.extend(
            {"topic": name, "recipe": item.recipe, "title": item.title, "keywords": list(item.keywords), "text": bagi_guide.without_keywords(item.text)}
            for item in found
        )
    content = {"format": FORMAT, "topics": topics, "recipes": recipes}
    size = len(export_mcp.render(content).encode("utf-8"))
    if size > MAX_FILE_BYTES:
        faults.append(f"{OUTPUT_FILE.as_posix()} would be {size} bytes, the limit is {MAX_FILE_BYTES}")
    if faults:
        raise GuideFaults(faults)
    return content


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Writes an app's assets/mcp/app.json from its mcp/guide/*.md")
    parser.add_argument("--root", required=True, type=Path, help="the app's root: the folder with its config/ and assets/")
    parser.add_argument("--check", action="store_true", help="write nothing, exit 1 when the file is stale")
    arguments = parser.parse_args(argv)
    if not arguments.root.is_dir():
        print(f"{arguments.root} is no folder", file=sys.stderr)
        return EXIT_BAD_ARGUMENT
    try:
        content = build(arguments.root)
    except GuideFaults as error:
        for fault in error.faults:
            print(f"refused: {fault}", file=sys.stderr)
        return EXIT_BAD_TEXT
    output = arguments.root / OUTPUT_FILE
    if content is None:
        if not output.is_file():
            return EXIT_FRESH
        print(f"{output} has no topic left in {SOURCE_DIR.as_posix()}/: delete it", file=sys.stderr)
        return EXIT_STALE
    text = export_mcp.render(content)
    if not arguments.check:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(text, encoding="utf-8", newline="\n")
        return EXIT_FRESH
    if output.is_file() and output.read_text(encoding="utf-8", errors="replace") == text:
        return EXIT_FRESH
    print(f"{output} is stale: run `python3 tools/control/export_app_guide.py --root <APP_ROOT>` of the engine and commit the file", file=sys.stderr)
    return EXIT_STALE


if __name__ == "__main__":
    sys.exit(main())
