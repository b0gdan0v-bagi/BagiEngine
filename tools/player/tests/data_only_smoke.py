"""Can a project of data and scripts still use the engine? Makes a project from the `empty` template and fills it through the MCP tools
of the editor alone, following the recipes of the guide that editor serves, then plays it (ctest BagiPlayerDataOnly, and
BagiPlayerDataOnlySealed with --sealed: the flat package of the editor on a friend's environment, as app_smoke.py makes it).

    python tools/player/tests/data_only_smoke.py --exe build/macos-debug/bin/BagiPlayer
    python tools/player/tests/data_only_smoke.py --exe build/macos-debug/bin/BagiPlayer --sealed

What is carried out is read from a recipe's text: its calls in backticks and its fenced blocks, the placeholders (`<name>`, `...`) filled
here. So a recipe that names a lost tool or an argument the editor refuses fails the run by its name. The program is started and quit
over the control API, as a person does it; only MCP calls write a file of the project. Art is ordered from a fake server of "My GPU machine"
on the loopback, signed in by the login file the editor keeps: signing in is the person's, so no call does it. The sent projects come from a
stand-in `bagi-ci` (app_smoke.stand_in_bagi_ci), which also takes the send of the made project; none is fetched: that would write into
the person's documents.
Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (no executable, a build without the editor).
"""

import argparse
import ast
import contextlib
import json
import math
import os
import re
import sys
import tempfile
import time
from collections.abc import Callable, Iterator
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "artgen" / "tests"))

import app_smoke  # noqa: E402  (puts tools/control and tools/export on the path)
import player_smoke  # noqa: E402
from app_process import AppLaunchError  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from fake_art_server import HELD_SUBJECT, TOKEN, FakeArtServer, Order, picture  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

# (topic, recipe) of the guide: what this check follows. A feature of the runtime or the editor that needs new calls adds its recipe here
FOLLOWED = (
    ("start", "what-this-app-is"),
    ("format", "make-or-open-a-project"),
    ("format", "open-a-project-sent-from-another-computer"),
    ("format", "send-a-project-to-artifacts"),
    ("format", "go-back-to-an-earlier-version"),
    ("format", "keep-notes-on-the-project"),
    ("bindings", "add-a-rule"),
    ("content", "a-ui-button"),
    ("content", "a-key-on-a-button"),
    ("content", "touch-controls"),
    ("content", "make-a-calculation-sheet"),
    ("content", "write-a-report-from-a-calculation-sheet"),
    ("scripts", "values-of-a-calculation-sheet"),
    ("scripts", "mouse-look"),
    ("scene3d", "ground-from-nothing-height-map-and-weight-map"),
    ("scene3d", "ground-from-nothing-material-node-walker"),
    ("scene3d", "ground-from-nothing-hide-the-repeat"),
    ("scripts", "3d-rays-sweeps-and-overlaps-from-a-script"),
    ("commands", "long-rows"),
    ("content", "check-and-save"),
    ("format", "export-an-android-app"),
    ("format", "run-an-apk-on-a-phone-or-an-emulator"),
    ("commands", "playing"),
    ("playtest", "write-and-run-a-scenario"),
    ("playtest", "record-a-scenario"),
    ("playtest", "walk-a-character-to-a-node"),
    ("scripts", "walk-a-character-to-a-point"),
    ("art", "order-a-picture-a-sound-or-a-model"),
    ("art", "a-model-from-a-picture"),
    ("art", "accept-a-variant"),
    ("art", "cancel-an-order"),
    ("art", "what-has-arrived"),
    ("art", "choose-where-art-is-made"),
    ("panels", "lay-out-the-editor"),
    ("scene3d", "finding-what-makes-a-3d-scene-heavy"),
    ("scene3d", "replace-a-model-and-look-at-it-from-three-sides"),
)

PROJECT_NAME = "Data only"
TEMPLATE = "Empty project"  # the manifest name of the template `empty`, which the dialog lists
NOTES_FILE = "PROJECT_NOTES.md"
SHEET = "Press"  # the name the check gives the sheet of the recipe
NOTE_TITLE = "What it is"
NOTE_TEXT = "A button, a key and a hero: what the data-only check makes."
BINDINGS = "AppBindings"  # the bindings document of that template
CANVAS = "Screen"  # its node with a UICanvasComponent
LABEL_SHOWN = "1"  # the label of the rule's recipe once the rule ran
LABEL_MISSED = "2"  # a text the label never shows, for a scenario that has to fail
LOOK_NODE = "Look"
GROUND = "ground"  # the file name of the terrain
GROUND_NODE = "Ground"  # the nodes of the ground's recipe that the probe asks about
HERO_NODE = "Hero"
PROBE_NODE = "Probe"
SWAP = "Swap"  # the model a recipe replaces, and the node that shows it
PROBE_SCRIPT = "assets/scripts/probe.luau"
SHOP_NODE = "Shop"
WALLED_NODE = "Walled"  # a second walker inside four walls
PEN_CENTER = (-3.5, 3.0)  # x, z on the flat disc of the ground
PEN_HALF = 1.5
WALK_STEPS = 60  # calls of step, enough for the walk of the script's recipe
SETTLE_STEPS = 8  # steps of the playing recipe, more than the walker's fall takes
# Runs the block of the queries' recipe as it is written: the check gives it the names it reads and keeps what it met.
# It also counts what the game hears of the touch button
PROBE = """local Probe = {{}}

function Probe:start()
    self.jumps = 0
    self:on("ActionEvent", self.onAction)
end

function Probe:onAction(event)
    if event.action == "{jump}" then
        self.jumps += 1
    end
end

function Probe:update()
    local from = vector.create(10, 30, 10)
    local to = vector.create(10, -10, 10)
    local center = vector.create(10, 3, 10)
{block}
    self.hitNode = if hit then hit.node.name else ""
    self.ground = self:find("{hero}", "CharacterControllerComponent"):GetGroundState()
end

return Probe
"""
LOGIN_FILE = "artgen-gpu-login.json"  # in the editor's folder, private: src/Widgets/ArtGen/Gpu/CLAUDE.md, "The sign-in"
# (preset, subject, the member of artgen_accept that names the asset, the name, the file the project gets)
ART = (
    ("sprite", "a red square", "sprite", "square", "assets/artgen/square.png"),
    ("sfx", "a short tone", "name", "tone", "assets/artgen/tone.wav"),
    ("model", "a small rig", "name", "rig", "assets/artgen/rig.glb"),
)
# The done order another computer left on the server: (id, subject, seed, the sprite it is accepted as)
ARRIVED = ("order-elsewhere", "a blue ring", 7, "ring")
ART_FROM_PICTURE = "idol"  # the name of the model ordered from the first of ART, the picture
ART_SOUND = player_smoke.ENGINE_DIR / "tests" / "BECore" / "AudioData" / "mono-24bit.flac"
ART_MODEL = player_smoke.ENGINE_DIR / "tests" / "BECore" / "ModelData" / "sample_rig.glb"
FOREIGN_MODEL = player_smoke.ENGINE_DIR / "tools" / "demo" / "assets" / "models" / "vegetation_tree.glb"  # levels of its own, not ours
ART_SECONDS = 60.0  # the editor looks at an order every few seconds
SCENARIO_SECONDS = 120.0
FAILING_WITHIN = 0.5  # game seconds the scenario that has to fail waits: its wait runs to the end, in a 3D scene of a debug build
CONNECT_SECONDS = 60.0  # ends a hung editor only
POLL_SECONDS = 0.1

_FENCE = re.compile(r"^```(\w*)\n(.*?)^```$", re.MULTILINE | re.DOTALL)
_SPAN = re.compile(r"`([^`\n]+)`")
_CALL = re.compile(r"[a-z][a-z0-9_]*\(.*\)")  # a tool's name: `input:captureCursor()` or `GetHeightAt(x, z)` of a script is none
_PLACEHOLDER = re.compile(r"<[A-Za-z]+>")
_LITERALS = {"true": True, "false": False, "null": None}


@dataclass(frozen=True)
class Call:
    """A call as a recipe writes it: `tool(positional, key=value)`. `...` and a bare word are placeholders."""

    text: str
    node: ast.Call

    @property
    def tool(self) -> str:
        return self.node.func.id

    def has(self, literal: dict) -> bool:
        written = {keyword.arg: keyword.value for keyword in self.node.keywords}
        for name, value in literal.items():
            node = written.get(name)
            if isinstance(node, ast.Name):
                if _LITERALS.get(node.id, node.id) != value:
                    return False
            elif not isinstance(node, ast.Constant) or node.value != value:
                return False
        return True


def value_of(node: ast.expr, name: str, fill: dict, where: str):
    """The value written at `node`, the argument or member `name`: placeholders are taken from `fill`, by `name` or by `<...>`."""
    if isinstance(node, ast.Constant) and isinstance(node.value, str):
        text = node.value
        for placeholder in _PLACEHOLDER.findall(text):
            check(placeholder in fill, f"{where}: no value for {placeholder}")
            text = text.replace(placeholder, fill[placeholder])
        return text
    if isinstance(node, ast.Constant) and node.value is not Ellipsis:
        return node.value
    if isinstance(node, ast.Name) and node.id in _LITERALS:
        return _LITERALS[node.id]
    if isinstance(node, (ast.Constant, ast.Name)):
        check(name in fill, f"{where}: no value for the placeholder of `{name}`")
        return fill[name]
    if isinstance(node, ast.Dict):
        return {key.value: value_of(value, key.value, fill, where) for key, value in zip(node.keys, node.values)}
    if isinstance(node, ast.List):
        return [value_of(item, name, fill, where) for item in node.elts]
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
        return -value_of(node.operand, name, fill, where)
    raise SmokeFailure(f"{where}: cannot read the value of `{name}`")


class Server:
    """The MCP server of a running editor, over the helper of app_smoke: no `mcp` package."""

    def __init__(self, port: int, token_file: Path):
        self._port = port
        self._token = ""
        self._id = 0
        deadline = time.monotonic() + CONNECT_SECONDS
        while True:
            try:
                self._token = token_file.read_text(encoding="utf-8").strip()
                opened = self._request("initialize", {"protocolVersion": app_smoke.MCP_PROTOCOL, "capabilities": {},
                                                      "clientInfo": {"name": "data_only_smoke", "version": "1"}})
                break
            except OSError as error:
                check(time.monotonic() < deadline, f"no MCP server on port {port} in {CONNECT_SECONDS} s: {error}")
                time.sleep(POLL_SECONDS)
        check("serverInfo" in opened.get("result", {}), f"initialize answered {opened}")
        listed = self._request("tools/list", {})
        self.tools = {tool["name"]: tool["inputSchema"] for tool in listed["result"]["tools"]}

    def _request(self, method: str, params: dict) -> dict:
        self._id += 1
        return app_smoke.mcp_call(self._port, self._token, {"jsonrpc": "2.0", "id": self._id, "method": method, "params": params})

    def text(self, tool: str, arguments: dict, why: str) -> str:
        answer = self._request("tools/call", {"name": tool, "arguments": arguments})
        check("result" in answer, f"{why}: {tool} answered {answer}")
        text = "\n".join(item["text"] for item in answer["result"]["content"] if item["type"] == "text")
        check(not answer["result"].get("isError"), f"{why}: {tool} {json.dumps(arguments)} was refused: {text}")
        return text

    def refusal(self, tool: str, arguments: dict, why: str) -> str:
        """The text of the refusal of a call that has to fail."""
        answer = self._request("tools/call", {"name": tool, "arguments": arguments})
        check("result" in answer and answer["result"].get("isError"), f"{why}: {tool} {json.dumps(arguments)} was not refused: {answer}")
        return "\n".join(item["text"] for item in answer["result"]["content"] if item["type"] == "text")

    def picture(self, tool: str, arguments: dict, why: str) -> None:
        answer = self._request("tools/call", {"name": tool, "arguments": arguments})
        result = answer.get("result", {})
        check(not result.get("isError") and any(item["type"] == "image" for item in result.get("content", [])),
              f"{why}: {tool} {json.dumps(arguments)} answered no picture: {result}")

    def ask(self, tool: str, arguments: dict | None = None, why: str = "the check") -> dict:
        return json.loads(self.text(tool, arguments or {}, why))


class Recipe:
    def __init__(self, server: Server, topic: str, slug: str):
        self.server = server
        self.name = f"the recipe {topic}/{slug}"
        text = server.text("guide", {"topic": topic, "recipe": slug}, self.name)
        self.blocks: dict[str, list[str]] = {}
        for language, block in _FENCE.findall(text):
            self.blocks.setdefault(language, []).append(block)
        self.calls: list[Call] = []
        for span in _SPAN.findall(_FENCE.sub("", text)):
            if not _CALL.fullmatch(span):
                continue
            try:
                node = ast.parse(span, mode="eval").body
            except SyntaxError:
                raise SmokeFailure(f"{self.name}: cannot read the call `{span}`") from None
            self.calls.append(Call(span, node))
        unknown = sorted({call.tool for call in self.calls} - server.tools.keys())
        check(not unknown, f"{self.name} names tools the server lacks: {', '.join(unknown)}")

    def block(self, language: str) -> str:
        check(language in self.blocks, f"{self.name} has no {language} block")
        return self.blocks[language][0]

    def follow_all(self, fill: dict) -> None:
        """Every call the recipe writes, in the order of its text; `document` is what its last doc_open answered."""
        check(bool(self.calls), f"{self.name} writes no call")
        fill = dict(fill)
        for call in self.calls:
            answer = self.server.ask(call.tool, self._read(call, fill), self.name)
            if call.tool == "doc_open":
                fill["document"] = answer["id"]

    def arguments(self, tool: str, fill: dict | None = None, **literal) -> dict:
        """The arguments of the first call of `tool` the recipe writes with the values of `literal`."""
        wanted = ", ".join(f"{name}={value!r}" for name, value in literal.items())
        found = [call for call in self.calls if call.tool == tool and call.has(literal)]
        check(bool(found), f"{self.name} writes no call {tool}({wanted})")
        return self._read(found[0], fill or {})

    def _read(self, call: Call, fill: dict) -> dict:
        required = self.server.tools[call.tool].get("required", [])
        check(len(call.node.args) <= len(required), f"{self.name}: `{call.text}` has more arguments by place than {call.tool} requires")
        written = [*zip(required, call.node.args), *((keyword.arg, keyword.value) for keyword in call.node.keywords)]
        return {name: value_of(value, name, fill, f"{self.name}, `{call.tool}`") for name, value in written}

    def run(self, tool: str, fill: dict | None = None, **literal) -> dict:
        return self.server.ask(tool, self.arguments(tool, fill, **literal), self.name)


def follow(server: Server) -> dict[str, Recipe]:
    """Every followed recipe as the server serves it, by its slug: a listed one that is gone fails before anything is made."""
    return {slug: Recipe(server, topic, slug) for topic, slug in FOLLOWED}


@contextlib.contextmanager
def editor(package: app_smoke.Package, work: Path, flags: list[str]) -> Iterator[Server]:
    ports: list[int] = []
    with app_smoke.running(package, work, app_smoke.mcp_flags(ports, ["--headless", *flags])) as (_client, _process):
        yield Server(ports[-1], work / "editor" / "mcp-token")


def check_card(server: Server, recipe: Recipe) -> None:
    """The card of an opened project names it, and was not cut down to the identity alone."""
    text = server.text("guide", recipe.arguments("guide", topic="app"), recipe.name)
    card = json.loads(text.split("\n", 1)[1])
    check(card.get("project", {}).get("name") == PROJECT_NAME and card["name"] == PROJECT_NAME and "panels" in card,
          f"{recipe.name}: the card does not name the project {PROJECT_NAME!r}: {text}")


def keep_notes(server: Server, recipe: Recipe, card: Recipe, project: Path) -> None:
    """A note is read back and kept in the project, and its text is no part of the card, which a client takes as instructions."""
    recipe.follow_all({"<section>": NOTE_TITLE, "<text>": NOTE_TEXT})
    notes = recipe.run("project_notes")
    check(notes["sections"] == [{"title": NOTE_TITLE, "text": NOTE_TEXT}], f"{recipe.name}: the notes read back {notes}")
    check((project / NOTES_FILE).is_file(), f"{recipe.name}: the project has no {NOTES_FILE}")
    told = server.text("guide", card.arguments("guide", topic="app"), card.name)
    check(NOTE_TEXT not in told and NOTE_TITLE not in told, f"{card.name}: the card holds the notes: {told}")
    check("project_notes reads them" in told, f"{card.name}: the card does not say that there are notes: {told}")


def make_project(server: Server, folder: Path) -> None:
    recipe = follow(server)["make-or-open-a-project"]
    row = recipe.run("editor_commands", id="project.new")
    check(row["available"] is True, f"{recipe.name}: this editor cannot make a project: {row}")
    recipe.run("editor_command", id="project.new")
    fill = {"<name>": PROJECT_NAME, "<folder>": str(folder), "<template>": TEMPLATE, "argument": "only"}
    for bind in ("newApp.name", "newApp.folder", "newApp.templateIndex"):
        recipe.run("editor_panel_set", fill, bind=bind)
    recipe.run("editor_command", fill, id="project.new.create")
    if not (folder / "project.xml").is_file():
        raise SmokeFailure(f"{recipe.name} made no project in {folder}: {server.ask('editor_panels', {'id': 'NewAppPanel'})}")
    manifest = (folder / "project.xml").read_text(encoding="utf-8")
    check(f'name="{PROJECT_NAME}"' in manifest and (folder / "config" / f"{BINDINGS}.xml").is_file(),
          f"{recipe.name}: {folder} is not a project of the template {TEMPLATE!r}: {manifest}")


@dataclass(frozen=True)
class Made:
    """What the recipes named, to press it, read it and find it in the files."""

    button: str
    key: str
    label: str
    script: str
    source: str
    touch_area: str
    touch_button: str
    touch_action: str


def add_content(recipes: dict[str, Recipe]) -> Made:
    fill = {"<Name>": BINDINGS, "<canvas>": CANVAS}
    rule = recipes["add-a-rule"]
    for tool in ("doc_list", "doc_open", "doc_list_insert", "doc_save", "scene_list_insert"):
        rule.run(tool, fill)

    button = recipes["a-ui-button"]
    element = json.loads(button.block("json"))
    button.run("scene_list_insert", {**fill, "value": element})

    key = recipes["a-key-on-a-button"]
    for tool in ("doc_open", "doc_list_insert", "doc_save"):
        key.run(tool)

    touch = recipes["touch-controls"]
    touch.run("scene_add_node")
    elements = [json.loads(block) for block in touch.blocks.get("json", [])]
    check(len(elements) == 3, f"{touch.name} has no three json blocks, a look area, a stick and a button")
    for control in elements:
        touch.run("scene_list_insert", {"value": control})
    area, _stick, jump = elements

    look = recipes["mouse-look"]
    source = look.block("lua")
    look.run("script_write", {"text": source})
    look.run("scene_add_node", {"<name>": LOOK_NODE})
    return Made(element["name"], key.arguments("doc_list_insert")["value"]["key"], rule.arguments("scene_list_insert", fill)["value"]["name"],
                look.arguments("script_write", {"text": source})["path"], source, area["name"], jump["name"], jump["components"][0]["action"])


def add_ground(server: Server, recipes: dict[str, Recipe], made: Made) -> dict[str, str]:
    """The ground and the walker by their recipes, and the probe of the queries. Answers the files the project has to hold, each with
    the name of the recipe that writes its path."""
    fill = {"<name>": GROUND}
    shape, scene = recipes["ground-from-nothing-height-map-and-weight-map"], recipes["ground-from-nothing-material-node-walker"]
    shape.follow_all(fill)
    scene.follow_all(fill)
    recipes["ground-from-nothing-hide-the-repeat"].follow_all(fill)

    source = PROBE.format(block=recipes["3d-rays-sweeps-and-overlaps-from-a-script"].block("lua"), hero=HERO_NODE, jump=made.touch_action)
    server.ask("script_write", {"path": PROBE_SCRIPT, "text": source})
    server.ask("scene_add_node", {"name": PROBE_NODE, "components": [{"type": "ScriptComponent", "script": PROBE_SCRIPT}]})
    # No check of the editor reports a texture of a material that is not there
    textures = scene.arguments("doc_put", {**fill, "document": ""}, path="textures")["value"]  # only the value is read
    made = [shape.arguments("terrain_edit", fill)["path"], shape.arguments("terrain_paint", fill)["path"]]
    return {**{texture["texturePath"]: scene.name for texture in textures.values()}, **dict.fromkeys(made, shape.name),
            scene.arguments("doc_open", fill)["path"]: scene.name}


def check_device_run(recipes: dict[str, Recipe], exports: bool) -> None:
    """The run on a device is not offered without `adb` (`check_data_only` takes it away), so nothing is ever installed."""
    recipe = recipes["run-an-apk-on-a-phone-or-an-emulator"]
    row = recipe.run("editor_commands", id="export.runOnDevice")
    check(row["available"] is False and row.get("unavailable"), f"{recipe.name}: a run on a device is offered without adb: {row}")
    # Without the export itself the row says that instead
    check(not exports or "adb" in row["unavailable"], f"{recipe.name}: the reason does not name adb: {row}")


def check_export(server: Server, recipes: dict[str, Recipe]) -> None:
    """The row of the export says whether this editor has it; where it has, the window takes the box of Android alone. No export runs
    (BagiEditorExportSmoke does)."""
    rows = recipes["long-rows"]
    row = rows.run("editor_commands", id="export.start")
    check(isinstance(row.get("available"), bool), f"{rows.name}: the row of the export does not say whether it is available: {row}")
    check(row["available"] or row.get("unavailable"), f"{rows.name}: the row of the export is not available and does not say why: {row}")
    check_device_run(recipes, row["available"])
    if not row["available"]:
        return
    android = recipes["export-an-android-app"]
    boxes = [android.arguments("editor_panel_set", bind=bind) for bind in ("export.android", "export.desktop")]
    opened = {panel["id"]: panel["open"] for panel in android.run("editor_panels")["panels"]}
    check(boxes[0]["id"] in opened, f"{android.name}: the editor lists no panel {boxes[0]['id']}: {sorted(opened)}")
    if not opened[boxes[0]["id"]]:
        android.run("editor_command", id="view.export")
    for box in boxes:
        chosen = server.ask("editor_panel_set", box, android.name)
        check(chosen["value"] == box["value"], f"{android.name}: the box was not taken: {chosen}")


def check_ground(server: Server, playing: Recipe, queries: Recipe) -> None:
    """In a play: the walker comes to stand, and a ray of the probe meets the ground."""
    for _ in range(SETTLE_STEPS):
        playing.run("step")
        state = server.ask("script_state", {"node": PROBE_NODE})["state"]
        if state.get("ground") == "OnGround":
            break
    # A block that fails leaves the probe's state empty, which would read as a fault of the walker
    printed = server.ask("script_log", {"mark": 0})["lines"]
    errors = [line["message"] for line in printed if line["level"] == "error" and PROBE_SCRIPT in line["message"]]
    check(not errors, f"{queries.name}: its block failed: {errors}")
    check(state.get("ground") == "OnGround", f"the walker does not stand on the ground: {state}")
    check(state.get("hitNode") == GROUND_NODE, f"the probe's ray meets {state.get('hitNode')!r}, not {GROUND_NODE!r}")


def check_sent_projects(recipe: Recipe) -> None:
    """The fetch says whether this computer can; where the stand-in runs, the list asked for shows its project."""
    row = recipe.run("editor_commands", id="project.fetch")
    if os.name == "nt":
        check(row["available"] is False and row.get("unavailable"), f"{recipe.name}: with no bagi-ci the fetch does not say why not: {row}")
        return
    check(row["available"] is True, f"{recipe.name}: the fetch is not available with a bagi-ci: {row}")
    recipe.run("editor_command", id="project.lists")
    deadline = time.monotonic() + CONNECT_SECONDS
    while True:
        builds = recipe.run("editor_panels", bind="projects.builds")
        if builds["count"]:
            break
        line = recipe.run("editor_panels", bind="projects.buildsLine")
        check(time.monotonic() < deadline, f"{recipe.name}: no sent project is listed in {CONNECT_SECONDS} s: {line}")
        time.sleep(POLL_SECONDS)
    check(builds["count"] == 1 and app_smoke.STAND_IN_PROJECT in json.dumps(builds["rows"]),
          f"{recipe.name}: the list is not the stand-in's: {builds}")
    recipe.run("editor_panels", bind="projects.local")


def check_send(recipe: Recipe) -> None:
    """The send says whether this computer can; where the stand-in runs, the open project is sent and then reads as sent."""
    row = recipe.run("editor_commands", id="project.send")
    if os.name == "nt":
        check(row["available"] is False and row.get("unavailable"), f"{recipe.name}: with no bagi-ci the send does not say why not: {row}")
        return
    check(row["available"] is True, f"{recipe.name}: the send is not available with a bagi-ci: {row}")
    recipe.run("editor_command", id="project.send")
    recipe.run("editor_panel_set", {"<note>": "from the smoke"}, bind="send.note")
    recipe.run("editor_command", id="project.send.start")
    deadline = time.monotonic() + CONNECT_SECONDS
    while True:
        sent = json.dumps(recipe.run("editor_panels", bind="send.sent"))
        if f"#{app_smoke.STAND_IN_SENT_BUILD} of" in sent:
            break
        status = recipe.run("editor_panels", bind="send.status")
        check(time.monotonic() < deadline, f"{recipe.name}: the project is not sent in {CONNECT_SECONDS} s: {status}")
        time.sleep(POLL_SECONDS)
    recipe.run("editor_command", id="project.send.close")
    recipe.run("editor_command", id="project.lists")
    while True:
        local = json.dumps(recipe.server.ask("editor_panels", {"id": "ProjectsPanel", "bind": "projects.local"}, recipe.name))
        if "same as in artifacts" in local:
            break
        check(time.monotonic() < deadline, f"{recipe.name}: the sent project is not marked as in artifacts: {local}")
        time.sleep(POLL_SECONDS)


def add_pen(server: Server) -> None:
    """A walker closed in by four static walls, from which there is no way to the shop. The walker inside, not the target: a search from
    outside covers the whole ground before it gives up."""
    x, z = PEN_CENTER
    server.ask("scene_add_node", {"name": WALLED_NODE, "components": [
        {"type": "TransformComponent", "x": x, "y": 4, "z": z},
        {"type": "CharacterControllerComponent"},
        {"type": "CapsuleColliderComponent", "radius": 0.3, "height": 1.8}]})
    length = 2 * PEN_HALF + 0.5
    sides = ((0, -PEN_HALF, length, 0.5), (0, PEN_HALF, length, 0.5), (-PEN_HALF, 0, 0.5, length), (PEN_HALF, 0, 0.5, length))
    for index, (dx, dz, width, depth) in enumerate(sides):
        server.ask("scene_add_node", {"name": f"Pen{index}", "components": [
            {"type": "TransformComponent", "x": x + dx, "y": 4, "z": z + dz},
            {"type": "RigidBodyComponent", "bodyType": "Static"},
            {"type": "BoxColliderComponent", "size": {"x": width, "y": 3, "z": depth}}]})


def walk_in_script(server: Server, recipes: dict[str, Recipe]) -> None:
    """The script of the recipe walks the hero to the shop. Its node goes again, so that no later play walks by itself."""
    recipe, playing = recipes["walk-a-character-to-a-point"], recipes["playing"]
    recipe.run("script_write", {"text": recipe.block("lua")})
    recipe.run("scene_add_node")
    node = recipe.arguments("scene_add_node")["name"]
    playing.run("play", paused=True)
    state: dict = {}
    for _ in range(WALK_STEPS):
        server.ask("step", {"frames": 10})
        state = server.ask("script_state", {"node": node})["state"]
        if state.get("state") == "Arrived":
            break
    printed = server.ask("script_log", {"mark": 0})["lines"]
    check(state.get("state") == "Arrived" and state.get("walking") is True and state.get("points", 0) > 1,
          f"{recipe.name}: the hero did not walk to the shop: {state}, {printed}")
    playing.run("stop")
    server.ask("scene_remove_node", {"node": node})


def walk_to_node(server: Server, recipes: dict[str, Recipe]) -> None:
    """The walk of the recipe, in a play and as a scenario, and a walker that is closed in."""
    recipe, playing = recipes["walk-a-character-to-a-node"], recipes["playing"]
    recipe.run("play", paused=True)
    recipe.run("step")
    walked = recipe.run("walk_to")
    check(walked["arrived"] is True, f"{recipe.name}: the hero did not arrive: {walked}")
    refused = server.refusal("walk_to", {"node": WALLED_NODE, "target": SHOP_NODE}, recipe.name)
    check("no_path" in refused, f"{recipe.name}: a walled-in walker was refused otherwise: {refused}")
    playing.run("stop")

    written = recipe.block("jsonl").replace("<app>", PROJECT_NAME)
    passed = run_scenario(recipes["write-and-run-a-scenario"], "walk", written)
    check(passed["state"] == "succeeded" and passed["result"]["passed"] == 1, f"{recipe.name}: the scenario did not pass: {passed}")


def follow_run(server: Server, recipe: Recipe, reached: Callable[[dict], bool], what: str) -> dict:
    """The answer of the recipe's artgen_state once `reached` says so of its run."""
    deadline = time.monotonic() + ART_SECONDS
    while True:
        state = recipe.run("artgen_state")
        if reached(state["run"]):
            return state
        check(time.monotonic() < deadline, f"{recipe.name}: the run is not {what} in {ART_SECONDS} s: {state['run']}, {state.get('gpu')}")
        time.sleep(POLL_SECONDS)


def choose_source(server: Server, recipe: Recipe) -> None:
    """The four sources read once the GPU server has answered, and My GPU machine made the default, by the recipe."""
    deadline = time.monotonic() + ART_SECONDS
    while True:
        listed = recipe.run("artgen_sources")
        sources = {source["id"]: source for source in listed["sources"]}
        check(list(sources) == ["comfyui", "gpu", "ci", "gemini"], f"{recipe.name}: other sources: {listed}")
        if sources["gpu"]["state"] == "ready":
            break
        check(time.monotonic() < deadline, f"{recipe.name}: My GPU machine is not ready in {ART_SECONDS} s: {sources['gpu']}")
        time.sleep(POLL_SECONDS)
    recipe.run("artgen_sources", target="gpu")
    kept = recipe.run("artgen_sources")["target"]
    check(kept == "gpu", f"{recipe.name}: the default is {kept!r}")


def order_art(server: Server, recipes: dict[str, Recipe], art: FakeArtServer) -> list[str]:
    """A picture, a sound, a model and a model from the accepted picture ordered, followed and accepted by the recipes, and one order
    cancelled. Answers the files the project has to hold."""
    order, accept, cancel = (recipes[slug] for slug in ("order-a-picture-a-sound-or-a-model", "accept-a-variant", "cancel-an-order"))
    state = order.run("artgen_state")
    check(state.get("gpu", {}).get("state") == "ready", f"{order.name}: the editor is not signed in: {state.get('gpu')}")
    presets = {preset["name"] for preset in state["service"]["presets"]}
    check({preset for preset, *_ in ART} <= presets, f"{order.name}: the editor lists no such presets: {sorted(presets)}")
    for preset, subject, member, name, _file in ART:
        order.run("artgen_generate", {"<preset>": preset, "<subject>": subject})
        run = follow_run(server, order, lambda run: run["state"] in ("Done", "Failed", "Cancelled"), "over")["run"]
        check(run["state"] == "Done" and run["variants"], f"{order.name}: the {preset} run ended so: {run}")
        accept.run("artgen_accept", {"seed": run["variants"][0]["seed"], "<name>": name}, **{member: "<name>"})

    picture = recipes["a-model-from-a-picture"]
    picture.run("artgen_generate", {"<subject>": "a red idol", "<image>": ART[0][4]})
    run = follow_run(server, order, lambda run: run["state"] in ("Done", "Failed", "Cancelled"), "over")["run"]
    check(run["state"] == "Done" and run["variants"], f"{picture.name}: the run ended so: {run}")
    accept.run("artgen_accept", {"seed": run["variants"][0]["seed"], "<name>": ART_FROM_PICTURE}, name="<name>")

    order.run("artgen_generate", {"<preset>": ART[0][0], "<subject>": HELD_SUBJECT})
    follow_run(server, order, lambda run: run.get("ahead") == 1, "in the server's queue")
    cancel.run("artgen_cancel")
    follow_run(server, cancel, lambda run: run["state"] == "Cancelled", "cancelled")
    held = [item.state for item in art.orders.values() if item.subject == HELD_SUBJECT]
    check(held == ["canceled"], f"{cancel.name}: the server was not told: {held}")
    return [*(file for *_, file in ART), f"assets/artgen/{ART_FROM_PICTURE}.glb"]


def accept_arrived(server: Server, recipe: Recipe, art: FakeArtServer) -> str:
    """A done order this editor never made, found, listed and accepted by the recipe. Answers the file the project has to hold."""
    order_id, subject, seed, name = ARRIVED
    # An order of another project is only listed as remote, so it carries the app the editor's own orders sent
    app = next(iter(art.orders.values())).app
    art.orders[order_id] = Order(order_id, order_id, app, "sprite", subject, "done", [("art", f"sprite_{seed}.png", picture(), seed)])

    deadline = time.monotonic() + ART_SECONDS
    while True:
        listed = recipe.run("artgen_inbox", refresh=True)
        found = [order for order in listed["orders"] if order["subject"] == subject]
        if found:
            break
        check(time.monotonic() < deadline, f"{recipe.name}: the server's order is not listed in {ART_SECONDS} s: {listed}")
        time.sleep(POLL_SECONDS)
    fill = {"<order>": found[0]["id"], "<name>": name}
    variants = recipe.run("artgen_inbox", fill, order="<order>")["variants"]
    check([variant["seed"] for variant in variants] == [seed], f"{recipe.name}: the order holds other variants: {variants}")
    recipe.run("artgen_accept", {**fill, "seed": seed}, sprite="<name>")
    return f"assets/artgen/{name}.png"


def sign_in(editor_folder: Path, url: str, token: str = TOKEN) -> None:
    """The login file as the panel's "Paste token" writes it."""
    editor_folder.mkdir(exist_ok=True)
    login = editor_folder / LOGIN_FILE
    login.touch(mode=0o600)
    login.write_text(json.dumps({"url": url, "token": token}), encoding="utf-8")


def check_frame_costs(server: Server, recipe: Recipe) -> None:
    """A headless editor draws no 3D, which the recipe's call has to say rather than fail on."""
    previewed = recipe.run("render_quality_preview", platform="android")
    check(previewed.get("preview") == previewed["platforms"]["android"], f"{recipe.name}: the preview answers {previewed}")
    recipe.run("render_quality_preview", level="off")
    costs = recipe.run("frame_costs", limit=10)
    check(costs["drawn"] is False and "draws no 3D" in costs.get("note", ""), f"{recipe.name}: the ground's scene answers {costs}")
    recipe.run("doc_open", path="config/RenderQualityConfig.xml")
    recipe.run("doc_set", document="config:RenderQualityConfig", path="medium.modelLodSkip", value=1)
    recipe.run("doc_save", document="config:RenderQualityConfig")
    server.ask("scene_add_node", {"name": "Field", "components": [{"type": "ModelScatterComponent"}]})
    recipe.run("scene_set", path="thinByQuality")
    written = server.ask("scene_get", {"node": "Field", "component": "ModelScatterComponent", "path": "thinByQuality"})["value"]
    check(written is False, f"{recipe.name}: the field's thinByQuality reads {written}")
    server.ask("scene_remove_node", {"node": "Field"})  # it names no model, which the project's check refuses
    imported = server.ask("asset_import", {"source": str(FOREIGN_MODEL), "name": "Tree"})
    replaced = recipe.run("model_make_lods", {"path": imported["path"]}, replace=True)
    check(replaced["path"] == imported["path"] and replaced["warnings"], f"{recipe.name}: replacing the tree's levels answers {replaced}")


def replace_model(server: Server, recipe: Recipe, project: Path) -> None:
    """The model a node shows is replaced, looked at and brought back: the same bytes, and no node more or less."""
    path = server.ask("asset_import", {"source": str(ART_MODEL), "name": SWAP})["path"]
    server.ask("scene_add_node", {"name": SWAP, "components": [{"type": "TransformComponent"},
                                                               {"type": "ModelRendererComponent", "model": path}]})
    server.ask("scene_save")
    nodes = server.ask("scene_tree")
    before = (project / path).read_bytes()
    fill = {"<name>": SWAP, "<file>": str(FOREIGN_MODEL), "<node>": SWAP}
    check(len(recipe.run("model_check", fill)["model"]["levels"]) == 1, f"{recipe.name}: the old model has levels")
    imported = recipe.run("asset_import", fill, replace=True)
    check(imported["replaced"] and (project / path).read_bytes() == FOREIGN_MODEL.read_bytes(), f"{recipe.name}: the import answers {imported}")
    for view in ("front", "left", "top"):
        server.picture("viewport_screenshot", recipe.arguments("viewport_screenshot", fill, view=view), recipe.name)
    recipe.run("play", paused=True)
    server.picture("viewport_screenshot", recipe.arguments("viewport_screenshot", fill, frames=8), recipe.name)
    recipe.run("stop")
    recipe.run("scene_save")
    recipe.run("project_restore", {"point": imported["restorePoint"], "paths": imported["written"]})
    check((project / path).read_bytes() == before, f"{recipe.name} did not bring {path} back")
    after = server.ask("scene_tree")
    check(after == nodes, f"{recipe.name} left the scene's nodes changed: {nodes} became {after}")


def make_sheet(server: Server, recipe: Recipe, project: Path) -> None:
    """The recipe's sheet: its first save meets the unit error it writes on purpose, the next one passes, the values are read and one
    is in the field a component links it to. The linked node goes again."""
    refused = False
    answers = {}
    for call in recipe.calls:
        arguments = recipe._read(call, {"<Name>": SHEET})
        if call.tool == "doc_save" and not refused:
            message = server.refusal(call.tool, arguments, recipe.name)
            check("torque" in message, f"{recipe.name}: the refusal does not name the row: {message}")
            refused = True
        else:
            answers[call.tool] = server.ask(call.tool, arguments, recipe.name)
    written = project / "config" / f"{SHEET}.xml"
    check(refused and written.is_file(), f"{recipe.name}: no refused save or no {written.name}")
    read = answers["sheet_read"]
    rows = {row["name"]: row for row in read["rows"]}
    check(read["ok"] and rows["torque"]["unit"] == "N*m" and rows["torque"]["max"]["ok"], f"{recipe.name}: the sheet reads {read}")
    linked = answers["scene_get"]["value"]
    check(math.isclose(linked, rows["torque"]["value"], rel_tol=1e-6), f"{recipe.name}: the linked field holds {linked}")
    server.ask("scene_remove_node", {"node": recipe.arguments("scene_add_node", {"<Name>": SHEET})["name"]})


def make_report(server: Server, recipe: Recipe, project: Path) -> None:
    """The reports of the sheet make_sheet() made: the LaTeX and the template are saved, a changed input changes the refill and a name the
    sheet lacks is refused."""
    answers = []
    for call in recipe.calls:
        answer = server.ask(call.tool, recipe._read(call, {"<Name>": SHEET}), recipe.name)
        if call.tool == "sheet_export":
            answers.append(answer)
            # A later fill writes over the same file
            written = project / answer["path"]
            check(written.is_file() and written.read_text(encoding="utf-8").startswith(answer["text"]), f"{recipe.name}: {answer['path']} does not hold the answer")
    latex, first, again = (answer["text"] for answer in answers)
    check("\\begin{document}" in latex and "$F$" in latex, f"{recipe.name}: no LaTeX document: {latex}")
    check((project / "assets" / "reports" / "report.tex").is_file(), f"{recipe.name}: the template was not saved")
    check(first.startswith("Torque ") and "\\[" in first and "{{%s." % SHEET not in first, f"{recipe.name}: the template is not filled: {first}")
    check(first != again, f"{recipe.name}: a changed input did not change the report: {again}")
    message = server.refusal("sheet_export", {"template": "assets/reports/report.tex", "text": "{{%s.nothing}}" % SHEET}, recipe.name)
    check("report_failed" in message and "nothing" in message, f"{recipe.name}: an unknown name is not refused by its name: {message}")


def read_sheet_in_script(server: Server, recipe: Recipe) -> None:
    """The script of the recipe reads the sheet make_sheet() made. Its node goes again, so that no later play runs it."""
    recipe.run("script_write", {"text": recipe.block("lua")})
    recipe.run("scene_add_node")
    recipe.run("play", paused=True)
    recipe.run("step")
    printed = [line["message"] for line in recipe.run("script_log")["lines"]]
    check(any("torque" in message and "true" in message for message in printed), f"{recipe.name}: the script printed {printed}")
    recipe.run("stop")
    server.ask("scene_remove_node", {"node": recipe.arguments("scene_add_node")["name"]})


def check_and_save(recipes: dict[str, Recipe]) -> None:
    save = recipes["check-and-save"]
    checked = save.run("content_validate")
    check(checked["ok"], f"{save.name}: the project has errors: {checked['findings']}")
    saved = save.run("scene_save")
    check(saved.get("notesStale") is True and "project_note_write" in saved.get("next", ""),
          f"{save.name}: a save after a change does not point at the notes: {saved}")


def ui_element(server: Server, name: str) -> dict:
    def walk(elements: list[dict]) -> Iterator[dict]:
        for element in elements:
            yield element
            yield from walk(element.get("children", []))

    tree = server.ask("ui_tree")
    found = [element for canvas in tree["canvases"] for element in walk(canvas["elements"]) if element["name"] == name]
    check(len(found) == 1, f"ui_tree shows no one element {name!r}: {tree}")
    return found[0]


def label_text(server: Server, label: str) -> str:
    return ui_element(server, label).get("text", "")


def look_rotation(server: Server) -> object:
    return server.ask("scene_get", {"node": LOOK_NODE, "component": "TransformComponent", "path": "rotation"})["value"]


def play(server: Server, recipes: dict[str, Recipe], made: Made) -> None:
    """Presses the button and then its key, each in a play of its own (a Stop forgets the variable), and turns the look script."""
    playing = recipes["playing"]

    def start() -> None:
        playing.run("play", paused=True)
        playing.run("step")
        shown = label_text(server, made.label)
        check(shown == "", f"{made.label!r} shows {shown!r} before anything was pressed")

    def step_and_read(press: str) -> None:
        playing.run("step")
        shown = label_text(server, made.label)
        check(shown == LABEL_SHOWN, f"after {press} the element {made.label!r} shows {shown!r}, not {LABEL_SHOWN!r}")

    start()
    check_ground(server, playing, recipes["3d-rays-sweeps-and-overlaps-from-a-script"])
    playing.run("ui_click", {"name": made.button})
    step_and_read(f"a click of {made.button!r}")
    playing.run("stop")

    start()
    playing.run("key_down", {"key": made.key})
    playing.run("step")
    playing.run("key_up", {"key": made.key})
    step_and_read(f"the key {made.key}")

    before = look_rotation(server)
    playing.run("mouse_move")
    playing.run("step")
    after = look_rotation(server)
    check(before != after, f"a mouse movement did not turn the node of the look script: its rotation stays {after}")
    playing.run("stop")


def play_touch(server: Server, recipes: dict[str, Recipe], made: Made) -> None:
    """The touch controls as their recipe tries them on a desktop: shown for the try, pressed and dragged, then left to touch devices
    and saved."""
    touch, playing = recipes["touch-controls"], recipes["playing"]
    touch.run("scene_set", value="Always")
    playing.run("play", paused=True)
    playing.run("step")
    playing.run("ui_click", {"name": made.touch_button})
    playing.run("step")
    heard = server.ask("script_state", {"node": PROBE_NODE})["state"].get("jumps")
    check(heard == 1, f"{touch.name}: a script heard the action of {made.touch_button!r} {heard} times, not once")
    rect = ui_element(server, made.touch_area)["outputRect"]
    start = {"x": rect["x"] + rect["w"] / 4, "y": rect["y"] + rect["h"] / 2}
    before = look_rotation(server)
    server.ask("drag_at", {**start, "to_x": start["x"] + rect["w"] / 2, "to_y": start["y"]}, touch.name)
    playing.run("step")
    after = look_rotation(server)
    check(before != after, f"{touch.name}: a drag over {made.touch_area!r} did not turn the node of the look script: {after}")
    playing.run("stop")
    touch.run("scene_set", value="Touch")
    touch.run("scene_save")


def run_scenario(recipe: Recipe, name: str, text: str) -> dict:
    """The ended job of the scenario `name`, written and run by the recipe."""
    recipe.run("scenario_write", {"<name>": name, "text": text})
    return ended_run(recipe, recipe.run("scenario_run", {"<name>": name}))


def ended_run(recipe: Recipe, started: dict) -> dict:
    """The job of a started scenario run once it ended, followed by the calls of `recipe`."""
    deadline = time.monotonic() + SCENARIO_SECONDS
    while True:
        job = recipe.run("job_status", {"id": started["job"]})
        if job["state"] != "running":
            return job
        check(time.monotonic() < deadline, f"{recipe.name}: the run has not ended in {SCENARIO_SECONDS} s: {job}")


def play_scenario(recipes: dict[str, Recipe], made: Made) -> None:
    """The recipe's scenario over the project's button passes; the same one expecting another text fails and says both texts."""
    recipe = recipes["write-and-run-a-scenario"]
    written = recipe.block("jsonl").replace("<app>", PROJECT_NAME).replace("<button>", made.button).replace("<label>", made.label)

    passed = run_scenario(recipe, "click", written.replace("<text>", LABEL_SHOWN))
    check(passed["state"] == "succeeded" and passed["result"]["passed"] == 1, f"{recipe.name}: the scenario did not pass: {passed}")

    hurried = written.replace('"within": 2', f'"within": {FAILING_WITHIN}')
    check(hurried != written, f"{recipe.name}: the scenario holds no wait of 2 s to shorten: {written}")
    failed = run_scenario(recipe, "click", hurried.replace("<text>", LABEL_MISSED))
    rows = failed.get("result", {}).get("scenarios", [])
    check(failed["state"] == "failed" and len(rows) == 1 and not rows[0]["passed"], f"{recipe.name}: the scenario did not fail: {failed}")
    check(LABEL_MISSED in rows[0].get("expected", "") and LABEL_SHOWN in rows[0].get("actual", ""),
          f"{recipe.name}: the report does not say what was expected and what came: {rows[0]}")


def record_scenario(recipes: dict[str, Recipe], made: Made) -> None:
    """A click of the project's button, recorded by the recipe, is in the written file, and the file passes."""
    recipe, runs = recipes["record-a-scenario"], recipes["write-and-run-a-scenario"]
    fill = {"<name>": "recorded"}

    def command(command_id: str) -> None:
        answer = recipe.run("editor_command", fill, id=command_id)
        refused = [row["value"] for row in answer["watch"] if row["bind"] == "scenarios.error" and row["value"]]
        check(not refused, f"{recipe.name}: {command_id} was refused: {refused}")

    if not any(panel["id"] == "ScenariosPanel" and panel["open"] for panel in recipe.run("editor_panels")["panels"]):
        recipe.run("editor_command", id="view.scenarios")
    command("scenario.record")
    recipe.run("step")
    recipes["playing"].run("ui_click", {"name": made.button})
    recipe.run("step")
    command("scenario.stopRecording")

    text = recipe.run("scenario_list", fill)["text"]
    check(made.button in text, f"{recipe.name}: the click of {made.button!r} is not in the recording: {text}")
    played = ended_run(runs, recipe.run("scenario_run", fill))
    check(played["state"] == "succeeded" and played["result"]["passed"] == 1, f"{recipe.name}: the recording did not pass: {played}")


def write_layout(project: Path, recipe: Recipe) -> None:
    """The two files the recipe shows, written as an agent's own file tool writes them."""
    workspaces, config = recipe.blocks.get("xml", ["", ""])
    for name, text in (("EditorWorkspaces.xml", workspaces), ("EditorConfig.xml", config)):
        check(bool(text), f"{recipe.name} has no text for {name}")
        (project / "config" / name).write_text(text, encoding="utf-8")


def check_layout(server: Server, recipe: Recipe) -> None:
    recipe.run("editor_command", id="workspace.app.Lab")
    answer = recipe.run("editor_panels")
    check(answer["layout"]["workspace"] == "Lab" and answer["layout"]["chatShown"] is False, f"{recipe.name}: the layout is {answer['layout']}")
    places = {row["id"]: row for row in answer["places"]}
    check(places["History"]["place"] == "Right" and places["History"]["open"] and not places["AssetBrowser"]["open"],
          f"{recipe.name}: the panels stand elsewhere: {places['History']}, {places['AssetBrowser']}")


def take_back(server: Server, recipe: Recipe, project: Path, made: Made) -> None:
    server.ask("script_write", {"path": made.script, "text": "return {}"}, recipe.name)
    points = server.ask("project_history", why=recipe.name)["points"]
    check(points[0]["label"] == f"script_write {made.script}", f"{recipe.name}: the newest point is not of the write: {points[0]}")
    recipe.follow_all({"point": points[1]["point"], "<path>": made.script})
    check((project / made.script).read_text(encoding="utf-8") == made.source, f"{recipe.name} did not bring {made.script} back")


def check_logs(server: Server) -> None:
    logged = server.ask("log_since", {"mark": 0, "level": "error"})
    check(not logged["lines"] and logged["dropped"] == 0, f"the editor logged errors: {logged['lines']}, dropped {logged['dropped']}")
    printed = server.ask("script_log", {"mark": 0})
    errors = [line for line in printed["lines"] if line["level"] == "error"]
    check(not errors, f"the scripts logged errors: {errors}")


def check_saved(project: Path, made: Made, ground: dict[str, str]) -> None:
    for relative, text in ((player_smoke.SCENE_CONFIG, f'name="{made.button}"'), (player_smoke.SCENE_CONFIG, f'name="{made.label}"'),
                           (Path("config") / f"{BINDINGS}.xml", "<binding "), (Path("config") / "InputActions.xml", f'key="{made.key}"'),
                           (Path(made.script), made.source),
                           (player_smoke.SCENE_CONFIG, f'name="{made.touch_button}"'), (player_smoke.SCENE_CONFIG, 'showOn="Touch"'),
                           (player_smoke.SCENE_CONFIG, "UITouchLookComponent"),
                           (Path("config") / "RenderQualityConfig.xml", 'modelLodSkip="1"')):
        path = project / relative
        check(path.is_file() and text in path.read_text(encoding="utf-8"), f"the project's {relative} does not hold {text!r}")
    for relative, recipe in ground.items():
        check((project / relative).is_file(), f"{recipe}: the project has no {relative}")


def check_data_only(package: app_smoke.Package, work: Path) -> None:
    project = work / "project"
    print("making a project: running", flush=True)
    with editor(package, work, []) as server:
        make_project(server, project)
    print("filling and playing it: running", flush=True)
    with FakeArtServer(sound=ART_SOUND, model=ART_MODEL) as art:
        sign_in(work / "editor", art.url)
        with editor(package, work, [f"--project={project}"]) as server:
            recipes = follow(server)
            check_card(server, recipes["what-this-app-is"])
            keep_notes(server, recipes["keep-notes-on-the-project"], recipes["what-this-app-is"], project)
            make_sheet(server, recipes["make-a-calculation-sheet"], project)
            read_sheet_in_script(server, recipes["values-of-a-calculation-sheet"])
            make_report(server, recipes["write-a-report-from-a-calculation-sheet"], project)
            made = add_content(recipes)
            ground = add_ground(server, recipes, made)
            check_frame_costs(server, recipes["finding-what-makes-a-3d-scene-heavy"])
            nodes = recipes["walk-a-character-to-a-node"]
            for name in (SHOP_NODE, "Wall"):
                nodes.run("scene_add_node", name=name)
            add_pen(server)
            check_and_save(recipes)
            take_back(server, recipes["go-back-to-an-earlier-version"], project, made)
            replace_model(server, recipes["replace-a-model-and-look-at-it-from-three-sides"], project)
            play(server, recipes, made)
            play_touch(server, recipes, made)
            walk_in_script(server, recipes)
            server.ask("scene_save")
            walk_to_node(server, recipes)
            play_scenario(recipes, made)
            record_scenario(recipes, made)
            check_export(server, recipes)
            check_sent_projects(recipes["open-a-project-sent-from-another-computer"])
            check_send(recipes["send-a-project-to-artifacts"])
            choose_source(server, recipes["choose-where-art-is-made"])
            accepted = order_art(server, recipes, art)
            accepted.append(accept_arrived(server, recipes["what-has-arrived"], art))
            check_logs(server)
    check_saved(project, made, ground)
    for relative in accepted:
        check((project / relative).is_file(), f"the recipes of art: the project has no {relative}")
    print("laying its editor out: running", flush=True)
    write_layout(project, recipes["lay-out-the-editor"])
    with editor(package, work, [f"--project={project}"]) as server:
        check_layout(server, follow(server)["lay-out-the-editor"])
        check_logs(server)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="a built BagiPlayer with the editor")
    parser.add_argument("--sealed", action="store_true", help="play the flat package of that build on a friend's environment")
    args = parser.parse_args(argv)
    exe = args.exe.expanduser().resolve()
    if not exe.is_file():
        print(f"SKIPPED: there is no {exe}")
        return EXIT_SKIPPED

    checkout = None if args.sealed else player_smoke.checkout_files()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = player_smoke.smoke_work_folder(temp_dir)
        try:
            if args.sealed:
                release = work / "latest.json"
                release.write_text(json.dumps({"version": "0.0.0", "url": app_smoke.RELEASE_LINK}), encoding="utf-8")
                package = app_smoke.make_package(exe, work, release.as_uri(), flat=True)
                before = app_smoke.package_files(package)
                app_smoke.friend_environment(work)
                check_data_only(package, work)
                app_smoke.check_untouched(package, before, "making and playing a project")
            else:
                user = work / "user"
                user.mkdir()
                os.environ["BAGI_PACKAGE_USER_DIR"] = str(user)
                os.environ["BAGI_EDITOR_DIR"] = str(work / "editor")
                os.environ["BAGI_CI"] = app_smoke.stand_in_bagi_ci(work)
                os.environ["BAGI_ADB"] = str(work / "no-adb")
                # The program writes its engine.log where it starts, which `running` looks for in the user folder
                check_data_only(app_smoke.Package(exe.parent, exe, player_smoke.ENGINE_DIR, "", user, bundle=False), work)
                player_smoke.check_checkout_unchanged(checkout, "making and playing a project")
        except app_smoke.Skipped as reason:
            print(f"SKIPPED: {reason}")
            return EXIT_SKIPPED
        except (SmokeFailure, AppLaunchError, ControlError, OSError, app_smoke.package_desktop.PackageError,
                app_smoke.scenes.SceneError) as error:
            print(f"FAILED: {error}")
            return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
