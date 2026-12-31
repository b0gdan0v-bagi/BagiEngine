"""The guide the MCP servers serve to a model that has no file of this repository: the topics of guide/ beside this file.

A topic is guide/<name>.md and, for one profile, guide/<name>.<profile>.md after it, so a text names only tools its reader has. A line
`<!-- include: <path from the engine root> -->` is replaced by that file, so an example is a file the engine runs and not a second copy.

A `## ` section of a topic is a recipe: what a model reads for one job. The line `<!-- keywords: a, b, c -->` directly under its heading names the
words a model would search for; it feeds `howto` and is dropped from every text served. `recipes()` lists them, `read(recipe=)` serves one.
"""

import os
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from bagi_hints import HINT_GROUPS, hints_for

GUIDE_DIR = Path(__file__).resolve().parent / "guide"
ENGINE_ROOT = Path(__file__).resolve().parents[2]

# The profile of a server: LOCAL starts apps, EDITOR edits the content of an editor that already runs, APP does that and writes its scripts (never the
# gateway), NATIVE is the editor's own server, which also runs the editor's commands and plays the app itself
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

# Programs a build puts beside the apps that are none; test programs end in "Tests"
NOT_APPS = ("BagiNativeProgramsTool", "BagiRoomClientProbe", "BagiRoomServer", "BagiRoomStoreCheck")
DEFAULT_PRESETS = {"darwin": "macos-debug", "win32": "windows-msvc-debug"}

_INCLUDE = re.compile(r"^<!-- include: (\S+) -->$", re.MULTILINE)
_KEYWORDS = re.compile(r"^<!-- keywords: (.*) -->$")
_KEYWORD_LINE = re.compile(r"^<!-- keywords: .* -->\n", re.MULTILINE)
_NOT_A_WORD = re.compile(r"[^a-z0-9_]+")
_ASCII_LOWER = {code: code + 32 for code in range(ord("A"), ord("Z") + 1)}

# howto: the longest query read, the shortest word kept, the most hits answered, the longest snippet; the C++ server (McpProtocol.cpp) writes the
# same rule
HOWTO_WORDS = 8
HOWTO_MIN_WORD = 3
HOWTO_HITS = 5
HOWTO_SNIPPET_BYTES = 160
# The bounds of a recipe of the editor's own server: keywords enough for howto to find it, and a text short enough to be read for one job
MIN_RECIPE_KEYWORDS = 3
MAX_RECIPE_KEYWORDS = 8
MAX_RECIPE_BYTES = 2000
# A call written in a text; a method of an object (`ui.SetVar`, `self:on`) is not one
CALL = re.compile(r"(?<![\w.:])([a-z][a-z0-9_]*)\(")
_XML_PROLOGUE_AND_COMMENTS = re.compile(r"<\?xml.*?\?>|<!--.*?-->", re.DOTALL)


class GuideError(Exception):
    """A topic the profile does not serve."""


@dataclass(frozen=True)
class Topic:
    summary: str
    # The profile a server needs for it: EDITOR is every server, APP those with the script tools, NATIVE the editor's own server alone, LOCAL only the one
    # that starts apps
    profile: str = EDITOR


TOPICS = {
    "start": Topic("what the engine is, how to work with the tools, what needs C++"),
    "project": Topic("a small app from data alone: the steps from a new folder to playing it", LOCAL),
    "format": Topic("what a project folder and its manifest hold, and what happens to one of another version"),
    "content": Topic("addresses, reading and editing scenes, UI and physics, checking and saving"),
    "bindings": Topic("events that call methods, written as data: buttons, scene switching, state machines"),
    "scripts": Topic("Luau scripts that compute rules: how one runs, what it can call, how to test it", APP),
    "animation": Topic("a clip on a node: tracks and keys that move, fade or turn a field over time"),
    "particles": Topic("a burst of particles on a click, and the look of the effect"),
    "audio": Topic("a sound that plays on an action"),
    "scene3d": Topic("3D: axes, camera, light and shadow, shapes, clicks, turning the camera from a script"),
    "commands": Topic("the editor's command rows (find, run, panels) and playing the app: play, step, status, screenshot, log, stop", NATIVE),
    "scenes": Topic("the scenes of the app: list them, open one, make a new one, and the question about unsaved edits", NATIVE),
    "nodefiles": Topic("a node file from a node of the scene, placing one, and what is refused", NATIVE),
    "panels": Topic("a panel's fields: read them, set one, then run the panel's button", NATIVE),
    "playtest": Topic("playtest scenarios: write one, run it, read the report", NATIVE),
    "tools": Topic("what each tool takes and answers: path syntax, value rules, errors", NATIVE),
    "limits": Topic("what is the person's alone (accounts, tokens, money), what nothing here does, and what to tell them", NATIVE),
    "calls": Topic("which calls answer at once, which after a frame or two, and which start long work", NATIVE),
    "art": Topic("pictures, sounds and 3D models ordered from a preset, followed and accepted into the app", NATIVE),
    "blender": Topic("a model from the person's open Blender: where to look first, the export settings, importing and placing it", NATIVE),
    "testing": Topic("playing an app, seeing it, clicking it, reading its log, recording", LOCAL),
    "errors": Topic("what a refused call means and what to do next"),
}


def topics(profile: str) -> list[str]:
    return [name for name, topic in TOPICS.items() if topic.profile in _SERVED[profile]]


@dataclass(frozen=True)
class Recipe:
    topic: str
    recipe: str  # the slug of the heading: what guide(topic, recipe) takes
    title: str
    keywords: tuple[str, ...]
    text: str  # the section with its heading line and without its keyword line


def read(topic: str, profile: str, recipe: str | None = None) -> str:
    """The text of a topic, or of one of its recipes, as a server of `profile` serves it. `topic` is only looked up: no path is made of a client's text."""
    text = _compose(topic, profile)
    if recipe is None:
        return without_keywords(text) + "\n"
    known = recipes_of(topic, text)
    found = [item for item in known if item.recipe == recipe] or [item for item in known if _lower(item.title) == _lower(recipe)]
    if not found:
        slugs = ", ".join(item.recipe for item in known)
        raise GuideError(f"the guide topic '{topic}' has no recipe '{recipe}'; its recipes are: {slugs}")
    return found[0].text + "\n"


def without_keywords(text: str) -> str:
    """`text` without its keyword lines: what a reader of the guide is served."""
    return _KEYWORD_LINE.sub("", text + "\n").removesuffix("\n")


def recipes(profile: str) -> list[Recipe]:
    """Every recipe of every topic the profile serves, the topics in TOPICS order and the sections in text order."""
    return [item for topic in topics(profile) for item in recipes_of(topic, _compose(topic, profile))]


def recipe_faults() -> list[str]:
    """One line for each bound a recipe of the editor's own server breaks and for each of its topics that has no recipe; empty for a sound guide."""
    found = recipes(NATIVE)
    faults = [fault for item in found for fault in recipe_bound_faults(item)]
    covered = {item.topic for item in found}
    faults.extend(f"guide topic {topic} has no recipe (a `## ` section)" for topic in topics(NATIVE) if topic not in covered)
    return faults


def recipe_bound_faults(item: Recipe) -> list[str]:
    """One line for each bound of a recipe that @p item breaks."""
    name = f"{item.topic}/{item.recipe}"
    faults = []
    if not MIN_RECIPE_KEYWORDS <= len(item.keywords) <= MAX_RECIPE_KEYWORDS:
        faults.append(f"recipe {name} has {len(item.keywords)} keywords, the limit is {MIN_RECIPE_KEYWORDS} to {MAX_RECIPE_KEYWORDS}")
    size = len(item.text.encode("utf-8"))
    if size > MAX_RECIPE_BYTES:
        faults.append(f"recipe {name} is {size} bytes, the limit is {MAX_RECIPE_BYTES}")
    return faults


def howto(profile: str, query: str) -> dict:
    """The recipes that answer a query, up to HOWTO_HITS of them, best first.

    A word of the query scores the best of 3 (in the title), 2 (in a keyword), 1 (in the text); a recipe scores the sum over the words. ASCII lower-casing
    only, so that the C++ server gives the same answer."""
    words = _query_words(query)
    if not words:
        raise GuideError(f"howto needs a query with a word of at least {HOWTO_MIN_WORD} letters or digits, such as howto(query=\"move a node\")")
    scored = []
    for item in recipes(profile):
        title, keywords, text = _lower(item.title), [_lower(word) for word in item.keywords], _lower(item.text)
        score = sum(max(_match(word, title, keywords, text)) for word in words)
        if score:
            scored.append((score, item))
    scored.sort(key=lambda pair: -pair[0])  # stable: a tie stays in table order
    if not scored:
        return {"hits": [], "total": 0, "topics": topics(profile), "hint": "nothing matches: try other words, or guide() lists the topics"}
    hits = [
        {
            "topic": item.topic,
            "recipe": item.recipe,
            "title": item.title,
            "snippet": _snippet(item.text),
            "read": f'guide(topic="{item.topic}", recipe="{item.recipe}")',
        }
        for _, item in scored[:HOWTO_HITS]
    ]
    return {"hits": hits, "total": len(scored)}


def _compose(topic: str, profile: str) -> str:
    """The text of a topic with its keyword lines, which `read` strips: no final newline."""
    served = topics(profile)
    if topic not in served:
        raise GuideError(f"there is no guide topic '{topic}'; the topics are: {', '.join(served)}")
    parts = [load(GUIDE_DIR / f"{topic}.md")]
    endings = [path for path in (GUIDE_DIR / f"{topic}.{ending}.md" for ending in _ENDINGS[profile]) if path.is_file()]
    if profile in _FIRST_ENDING_ONLY:
        endings = endings[:1]
    parts.extend(load(path) for path in endings)
    if topic == "errors":
        parts.append(_hint_list(profile))
    if topic == "start":
        parts.append(_topic_list(served))
        if profile == LOCAL:
            parts.append(_built_list(ENGINE_ROOT))
    return "\n\n".join(parts)


def recipes_of(topic: str, text: str) -> list[Recipe]:
    """The `## ` sections of @p text, which keeps its keyword lines, as the recipes of @p topic."""
    found: list[Recipe] = []
    slugs: dict[str, int] = {}
    fenced = False
    lines: list[str] = []
    heading = ""

    def close() -> None:
        if not heading:
            return
        slug = _slug(heading)
        slugs[slug] = slugs.get(slug, 0) + 1
        keywords = _KEYWORDS.match(lines[0]) if lines else None
        body = lines[1:] if keywords else lines
        words = tuple(word.strip() for word in keywords[1].split(",") if word.strip()) if keywords else ()
        recipe = slug if slugs[slug] == 1 else f"{slug}-{slugs[slug]}"
        found.append(Recipe(topic, recipe, heading, words, "\n".join([f"## {heading}", *body]).strip()))

    for line in text.split("\n"):
        if line.startswith("```"):
            fenced = not fenced
        if line.startswith("## ") and not fenced:
            close()
            heading, lines = line[3:].strip(), []
        else:
            lines.append(line)
    close()
    return found


def _slug(heading: str) -> str:
    return _NOT_A_WORD.sub("-", _lower(heading)).strip("-")


def _lower(text: str) -> str:
    return text.translate(_ASCII_LOWER)


def _query_words(query: str) -> list[str]:
    if not isinstance(query, str):
        return []
    words = [word for word in _NOT_A_WORD.split(_lower(query)) if len(word) >= HOWTO_MIN_WORD]
    return list(dict.fromkeys(words))[:HOWTO_WORDS]


def _match(word: str, title: str, keywords: list[str], text: str) -> tuple[int, int, int]:
    return (3 if word in title else 0, 2 if any(word in keyword for keyword in keywords) else 0, 1 if word in text else 0)


def _snippet(text: str) -> str:
    """The first line of a recipe's body, cut to HOWTO_SNIPPET_BYTES at a character boundary."""
    line = next((line for line in text.split("\n")[1:] if line.strip()), "")
    return line.encode("utf-8")[:HOWTO_SNIPPET_BYTES].decode("utf-8", errors="ignore")


def built_apps(root: Path) -> dict[str, list[str]]:
    """The app programs under <root>/build/<preset>/bin (and bin/<Config> of a multi-config preset), by preset."""
    found: dict[str, set[str]] = {}
    for pattern in ("build/*/bin/*", "build/*/bin/*/*"):
        for path in root.glob(pattern):
            if sys.platform == "win32":
                name = path.stem if path.suffix == ".exe" else ""
            else:
                name = path.name if not path.suffix and os.access(path, os.X_OK) else ""
            if name and path.is_file() and not name.endswith("Tests") and name not in NOT_APPS:
                found.setdefault(path.relative_to(root / "build").parts[0], set()).add(name)
    return {preset: sorted(names) for preset, names in sorted(found.items())}


def load(path: Path) -> str:
    """The text of one file of the guide, its includes resolved and its keyword lines kept."""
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
    lines = [f"- `{name}`: {TOPICS[name].summary}" for name in served]
    return "\n".join(["## Topics", "<!-- keywords: topics, list, guide, what to read -->", "Read one with guide(topic):", *lines])


def _hint_list(profile: str) -> str:
    """The codes of the hints of the profile's server, one recipe per group, each with its codes among its keywords."""
    hints = hints_for(profile == NATIVE)
    sections = []
    for title, codes in HINT_GROUPS.items():
        lines = [f"- `{code}`: {hints[code]}" for code in codes]
        sections.append("\n".join([f"## Codes of {title}", f"<!-- keywords: error codes, {', '.join(codes)} -->", "", *lines]))
    return "\n\n".join(sections)


def _built_list(root: Path) -> str:
    built = built_apps(root)
    if not built:
        preset = DEFAULT_PRESETS.get(sys.platform, "<preset>")
        command = f"cmake --preset {preset} && cmake --build --preset {preset} --target BagiPlayer"
        return f"## Built on this machine\nNo app is built in {root}: run `{command}` there (`cmake --list-presets` names the presets)."
    lines = [f'- preset "{preset}": {", ".join(names)}' for preset, names in built.items()]
    return "\n".join(["## Built on this machine", f"In {root}, for launch_app's `preset` and `app` (an app built elsewhere: its path as `exe`):", *lines])
