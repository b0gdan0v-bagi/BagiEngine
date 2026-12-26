"""Can a project of data and scripts still use the engine? Makes a project from the `empty` template and fills it through the MCP tools
of the editor alone, following the recipes of the guide that editor serves, then plays it (ctest BagiPlayerDataOnly, and
BagiPlayerDataOnlySealed with --sealed: the flat package of the editor on a friend's environment, as app_smoke.py makes it).

    python tools/player/tests/data_only_smoke.py --exe build/macos-debug/bin/BagiPlayer
    python tools/player/tests/data_only_smoke.py --exe build/macos-debug/bin/BagiPlayer --sealed

What is carried out is read from a recipe's text: its calls in backticks and its fenced blocks, the placeholders (`<name>`, `...`) filled
here. So a recipe that names a lost tool or an argument the editor refuses fails the run by its name. The program is started and quit
over the control API, as a person does it; only MCP calls write a file of the project.
Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (no executable, a build without the editor).
"""

import argparse
import ast
import contextlib
import json
import os
import re
import sys
import tempfile
import time
from collections.abc import Iterator
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import app_smoke  # noqa: E402  (puts tools/control and tools/export on the path)
import player_smoke  # noqa: E402
from app_process import AppLaunchError, free_port  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

# (topic, recipe) of the guide: what this check follows. A feature of the runtime or the editor that needs new calls adds its recipe here
FOLLOWED = (
    ("format", "make-or-open-a-project"),
    ("bindings", "add-a-rule"),
    ("content", "a-ui-button"),
    ("content", "a-key-on-a-button"),
    ("scripts", "mouse-look"),
    ("content", "check-and-save"),
    ("commands", "playing"),
)

PROJECT_NAME = "Data only"
TEMPLATE = "Empty project"  # the manifest name of the template `empty`, which the dialog lists
BINDINGS = "AppBindings"  # the bindings document of that template
CANVAS = "Screen"  # its node with a UICanvasComponent
LABEL_SHOWN = "1"  # the label of the rule's recipe once the rule ran
LOOK_NODE = "Look"
CONNECT_SECONDS = 30.0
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

    def arguments(self, tool: str, fill: dict | None = None, **literal) -> dict:
        """The arguments of the first call of `tool` the recipe writes with the values of `literal`."""
        wanted = ", ".join(f"{name}={value!r}" for name, value in literal.items())
        found = [call for call in self.calls if call.tool == tool and call.has(literal)]
        check(bool(found), f"{self.name} writes no call {tool}({wanted})")
        node, fill = found[0].node, fill or {}
        required = self.server.tools[tool].get("required", [])
        check(len(node.args) <= len(required), f"{self.name}: `{found[0].text}` has more arguments by place than {tool} requires")
        written = [*zip(required, node.args), *((keyword.arg, keyword.value) for keyword in node.keywords)]
        return {name: value_of(value, name, fill, f"{self.name}, `{tool}`") for name, value in written}

    def run(self, tool: str, fill: dict | None = None, **literal) -> dict:
        return self.server.ask(tool, self.arguments(tool, fill, **literal), self.name)


def follow(server: Server) -> dict[str, Recipe]:
    """Every followed recipe as the server serves it, by its slug: a listed one that is gone fails before anything is made."""
    return {slug: Recipe(server, topic, slug) for topic, slug in FOLLOWED}


@contextlib.contextmanager
def editor(package: app_smoke.Package, work: Path, flags: list[str]) -> Iterator[Server]:
    port = free_port()
    with app_smoke.running(package, work, ["--headless", "--mcp", f"--mcp-port={port}", *flags]):
        yield Server(port, work / "editor" / "mcp-token")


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

    look = recipes["mouse-look"]
    source = look.block("lua")
    look.run("script_write", {"text": source})
    look.run("scene_add_node", {"<name>": LOOK_NODE})
    return Made(element["name"], key.arguments("doc_list_insert")["value"]["key"], rule.arguments("scene_list_insert", fill)["value"]["name"],
                look.arguments("script_write", {"text": source})["path"], source)


def check_and_save(recipes: dict[str, Recipe]) -> None:
    save = recipes["check-and-save"]
    checked = save.run("content_validate")
    errors = [finding for finding in checked["findings"] if finding["severity"] == "error"]
    check(not errors, f"{save.name}: the project has errors: {errors}")
    save.run("scene_save")


def label_text(server: Server, label: str) -> str:
    def walk(elements: list[dict]) -> Iterator[dict]:
        for element in elements:
            yield element
            yield from walk(element.get("children", []))

    tree = server.ask("ui_tree")
    found = [element for canvas in tree["canvases"] for element in walk(canvas["elements"]) if element["name"] == label]
    check(len(found) == 1, f"ui_tree shows no one element {label!r}: {tree}")
    return found[0].get("text", "")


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
    playing.run("ui_click", {"name": made.button})
    step_and_read(f"a click of {made.button!r}")
    playing.run("stop")

    start()
    playing.run("key_down", {"key": made.key})
    playing.run("step")
    playing.run("key_up", {"key": made.key})
    step_and_read(f"the key {made.key}")

    turned = {"node": LOOK_NODE, "component": "TransformComponent", "path": "rotation"}
    before = server.ask("scene_get", turned)["value"]
    playing.run("mouse_move")
    playing.run("step")
    after = server.ask("scene_get", turned)["value"]
    check(before != after, f"a mouse movement did not turn the node of the look script: its rotation stays {after}")
    playing.run("stop")


def check_logs(server: Server) -> None:
    logged = server.ask("log_since", {"mark": 0, "level": "error"})
    check(logged["errors"] == 0 and logged["dropped"] == 0, f"the editor logged errors: {logged['lines']}")
    printed = server.ask("script_log", {"mark": 0})
    errors = [line for line in printed["lines"] if line["level"] == "error"]
    check(not errors, f"the scripts logged errors: {errors}")


def check_saved(project: Path, made: Made) -> None:
    for relative, text in ((player_smoke.SCENE_CONFIG, f'name="{made.button}"'), (player_smoke.SCENE_CONFIG, f'name="{made.label}"'),
                           (Path("config") / f"{BINDINGS}.xml", "<binding "), (Path("config") / "InputActions.xml", f'key="{made.key}"'),
                           (Path(made.script), made.source)):
        path = project / relative
        check(path.is_file() and text in path.read_text(encoding="utf-8"), f"the project's {relative} does not hold {text!r}")


def check_data_only(package: app_smoke.Package, work: Path) -> None:
    project = work / "project"
    print("making a project: running", flush=True)
    with editor(package, work, []) as server:
        make_project(server, project)
    print("filling and playing it: running", flush=True)
    with editor(package, work, [f"--project={project}"]) as server:
        recipes = follow(server)
        made = add_content(recipes)
        check_and_save(recipes)
        play(server, recipes, made)
        check_logs(server)
    check_saved(project, made)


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
        work = Path(temp_dir).resolve()  # the editor answers with resolved paths, and /tmp of macOS is a link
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
