"""The guide the MCP servers serve to a model that has no file of this repository: the topics of guide/ beside this file.

A topic is guide/<name>.md and, for one profile, guide/<name>.<profile>.md after it, so a text names only tools its reader has. A line
`<!-- include: <path from the engine root> -->` is replaced by that file, so an example is a file the engine runs and not a second copy.
"""

import os
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from bagi_hints import HINTS

GUIDE_DIR = Path(__file__).resolve().parent / "guide"
ENGINE_ROOT = Path(__file__).resolve().parents[2]

# The profile of a server: LOCAL starts games, EDITOR edits the content of an editor that already runs, APP does that and writes its scripts (the
# sidecar's chat, never the gateway), NATIVE is the editor's own server, which also runs the editor's commands and plays the game itself
LOCAL = "local"
EDITOR = "editor"
APP = "app"
NATIVE = "native"

# Which topics a profile serves, by the profile a topic needs, and which endings of a topic it reads, in order
_SERVED = {LOCAL: (LOCAL, APP, EDITOR), APP: (APP, EDITOR), EDITOR: (EDITOR,), NATIVE: (NATIVE, APP, EDITOR)}
_ENDINGS = {LOCAL: (LOCAL,), APP: (EDITOR, APP), EDITOR: (EDITOR,), NATIVE: (NATIVE, APP, EDITOR)}
# A profile that reads the first ending that exists instead of all of them: an ending of the editor's own server replaces the ones that say the
# model cannot play, which the other profiles' texts are true for
_FIRST_ENDING_ONLY = (NATIVE,)

# Programs a build puts beside the games that are none; test programs end in "Tests"
NOT_GAMES = ("BagiNativeProgramsTool", "BagiRoomClientProbe", "BagiRoomServer", "BagiRoomStoreCheck")
DEFAULT_PRESETS = {"darwin": "macos-debug", "win32": "windows-msvc-debug"}

_INCLUDE = re.compile(r"^<!-- include: (\S+) -->$", re.MULTILINE)
_XML_PROLOGUE_AND_COMMENTS = re.compile(r"<\?xml.*?\?>|<!--.*?-->", re.DOTALL)


class GuideError(Exception):
    """A topic the profile does not serve."""


@dataclass(frozen=True)
class Topic:
    summary: str
    # The profile a server needs for it: EDITOR is every server, APP those with the script tools, NATIVE the editor's own server alone, LOCAL only the one
    # that starts games
    profile: str = EDITOR


TOPICS = {
    "start": Topic("what the engine is, how to work with the tools, what needs C++"),
    "project": Topic("a small game from data alone: the steps from a new folder to playing it", LOCAL),
    "format": Topic("what a project folder and its manifest hold, and what happens to one of another version"),
    "content": Topic("addresses, reading and editing scenes, UI and physics, checking and saving"),
    "bindings": Topic("events that call methods, written as data: buttons, scene switching, state machines"),
    "scripts": Topic("Luau scripts that compute rules: how one runs, what it can call, how to test it", APP),
    "commands": Topic("the editor's command rows (find, run, panels) and playing the game: play, step, status, screenshot, log, stop", NATIVE),
    "panels": Topic("a panel's fields: read them, set one, then run the panel's button", NATIVE),
    "tools": Topic("what each tool takes and answers: path syntax, value rules, errors", NATIVE),
    "testing": Topic("playing a game, seeing it, clicking it, reading its log, recording", LOCAL),
    "errors": Topic("what a refused call means and what to do next"),
}


def topics(profile: str) -> list[str]:
    return [name for name, topic in TOPICS.items() if topic.profile in _SERVED[profile]]


def read(topic: str, profile: str) -> str:
    """The text of a topic as a server of `profile` serves it. `topic` is only looked up: no path is made of a client's text."""
    served = topics(profile)
    if topic not in served:
        raise GuideError(f"there is no guide topic '{topic}'; the topics are: {', '.join(served)}")
    parts = [_load(GUIDE_DIR / f"{topic}.md")]
    endings = [path for path in (GUIDE_DIR / f"{topic}.{ending}.md" for ending in _ENDINGS[profile]) if path.is_file()]
    if profile in _FIRST_ENDING_ONLY:
        endings = endings[:1]
    parts.extend(_load(path) for path in endings)
    if topic == "errors":
        parts.append("\n".join(f"- `{code}`: {hint}" for code, hint in HINTS.items()))
    if topic == "start":
        parts.append(_topic_list(served))
        if profile == LOCAL:
            parts.append(_built_list(ENGINE_ROOT))
    return "\n\n".join(parts) + "\n"


def built_games(root: Path) -> dict[str, list[str]]:
    """The game programs under <root>/build/<preset>/bin (and bin/<Config> of a multi-config preset), by preset."""
    found: dict[str, set[str]] = {}
    for pattern in ("build/*/bin/*", "build/*/bin/*/*"):
        for path in root.glob(pattern):
            if sys.platform == "win32":
                name = path.stem if path.suffix == ".exe" else ""
            else:
                name = path.name if not path.suffix and os.access(path, os.X_OK) else ""
            if name and path.is_file() and not name.endswith("Tests") and name not in NOT_GAMES:
                found.setdefault(path.relative_to(root / "build").parts[0], set()).add(name)
    return {preset: sorted(names) for preset, names in sorted(found.items())}


def _load(path: Path) -> str:
    return _INCLUDE.sub(_include, path.read_text(encoding="utf-8")).strip()


def _include(match: re.Match[str]) -> str:
    path = ENGINE_ROOT / match[1]
    try:
        text = path.read_text(encoding="utf-8")
    except OSError:
        return "(the example is not part of this installation)"
    # The comments of a file speak to a reader of the repository, and point at documents this reader does not have
    return f"```{path.suffix[1:]}\n{_XML_PROLOGUE_AND_COMMENTS.sub('', text).strip()}\n```"


def _topic_list(served: list[str]) -> str:
    lines = [f"- `{name}`: {TOPICS[name].summary}" for name in served if name != "start"]
    return "\n".join(["## Topics", "Read one with guide(topic):", *lines])


def _built_list(root: Path) -> str:
    built = built_games(root)
    if not built:
        preset = DEFAULT_PRESETS.get(sys.platform, "<preset>")
        command = f"cmake --preset {preset} && cmake --build --preset {preset} --target BagiPlayer"
        return f"## Built on this machine\nNo game is built in {root}: run `{command}` there (`cmake --list-presets` names the presets)."
    lines = [f'- preset "{preset}": {", ".join(names)}' for preset, names in built.items()]
    return "\n".join(["## Built on this machine", f"In {root}, for launch_game's `preset` and `game` (a game built elsewhere: its path as `exe`):", *lines])
