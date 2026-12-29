"""Control smoke test of BagiPlayer (the ctest entry BagiPlayerControlSmoke, `be_add_app_control_tests`).

The real executable on copies of the sample project in a temp folder: the cook of a project, the refusal of a folder that is none, the play of the
sample in the headless editor, its script and the hot reload of it, what its scripts store over a restart of the process and the clearing of it (a
client's Play, so the test values of `bagi.store`, never the person's) and in the Play run mode of a launch by `AppSession`, the
saves of the editor and the script writes, which go into the project and never into the checkout, the migration of an older copy on open, the recipe
of the MCP guide topic `project` on a new project (its script included, with the script guide of that program), the settings screen and
live chart recipes of the topic `scripts` and its game of several scripts, each on a new project, an agent's first 2D game in an empty
project (a sprite imported from a file, a body a script pushes, an unused file deleted), a new project of every game template played and one made
through the editor's "New app" dialog. A `TestsConfig.xml` that an app of an older engine left in its `config/` does no harm: the cook copies it,
the start logs nothing and `content_validate` of the project finds no error. No session leaves a Warning or Error in the log. A build without the editor leaves out every session in
the editor, each named as SKIPPED, but the migration of the older copy, which it checks in the Play run mode. Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (the executable is not built).
"""

import argparse
import ast
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ElementTree
from pathlib import Path
from unittest import mock

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control" / "tests"))

import bagi_guide  # noqa: E402
import bagi_scripts  # noqa: E402
from bagi_control_client import BagiControlClient, ControlError  # noqa: E402
from bagi_project import BINDINGS_FILE, content_version, create_project, engine_version, template_ids  # noqa: E402
from bagi_session import AppSession, SessionError  # noqa: E402
from app_process import preset_executable  # noqa: E402
from smoke import EXIT_FAILED, SmokeFailure, check, expect_error, find_ui_element, run_smoke  # noqa: E402

PLAYER_DIR = ENGINE_DIR / "tools" / "player"
SAMPLE_DIR = PLAYER_DIR / "projects" / "sample"
CHECKOUT_CONTENT = [ENGINE_DIR / "config", ENGINE_DIR / "assets", PLAYER_DIR / "config", SAMPLE_DIR]  # what no editor session on a copy may write
SCENE_CONFIG = Path("config") / "SceneConfig.xml"
NODE_FILE = Path("config") / "nodes" / "Crate.xml"
BINDINGS = Path("config") / "SampleBindings.xml"
RECIPE_BINDINGS = ENGINE_DIR / "tools" / "control" / "guide" / "project-bindings.xml"
EDITED_WIDTH = 1000  # a referenceWidth that neither scene file holds
SPRITE_LIBRARY = Path("config") / "TextureLibrary.xml"
PICTURE = ENGINE_DIR / "tools" / "demo" / "assets" / "textures" / "demo_grade_lut.png"  # any picture outside the new project
SETTINGS_SCRIPT = "assets/scripts/settings.luau"
THEMES = Path("config") / "UIThemes.xml"
CHART_SCRIPT = "assets/scripts/chart.luau"
PUSH_SCRIPT = "assets/scripts/push.luau"
GAME_SCRIPTS = {"a-game-of-several-scripts-the-mine": "assets/scripts/mine.luau", "a-game-of-several-scripts-the-score": "assets/scripts/score.luau"}
PUSH_SOURCE = """local Push = {}

function Push:start()
    self:component("RigidBodyComponent").linearVelocity = vector.create(120, 0, 0)
end

return Push
"""
SCRIPT = "assets/scripts/level.luau"
SCRIPT_STARTED = "level.luau: started"  # what its `start` prints
COUNTING_SOURCE = """local Counter = {}

function Counter:start()
    local starts = bagi.store.get("starts", 0) + 1
    bagi.store.set("starts", starts)
    print("starts: " .. starts)
end

return Counter
"""
FLAG_STEP = 60  # the script's `step`: how far a press of Score lifts the flag
WRITTEN_STEP = 100  # what `script_write` changes it to
OUTSIDE_STEP = 30  # and what an edit of the file from outside changes it to
BELLS = 4  # of the template echo-bells
BELL_ROUNDS = 2  # enough to see the tune grow
DROPS = 4  # of the template rain-barrel
CAUGHT = 2  # a score reached by steering both ways
POLLS = 400  # more than a game needs to get where the smoke takes it
PLAY_ON = {"frames": 1, "dt": 0.1}  # game time between two looks at a game: one frame, since each one costs real time
GUIDE_CUT_MARK = "(cut here:"  # the last line of a `script_guide` answer that was over its limit (LuauHost/ScriptGuide.cpp)
EXIT_NO_PROJECT = 2  # kProjectExitUsage
RUN_TIMEOUT_SECONDS = 60.0  # of a run with no control API that only starts and refuses
COOK_TIMEOUT_SECONDS = 300.0  # of a cook: with an empty shader cache it compiles every shader
# A config the engine no longer reads, as an app of an older engine may still hold it, with a type of the app's own
LEFTOVER_CONFIG = Path("config/TestsConfig.xml")
LEFTOVER_SOURCE = b'<root><tests><test type="MyAppCheck" enabled="true"/></tests></root>\n'
NO_EDITOR_WARNING = "this build has no editor"  # logged by a build without the editor that is started with --editor


def smoke_work_folder(temp_dir: str) -> Path:
    """The folder a smoke works in, below `temp_dir`: its name has Cyrillic letters and a space, so every path the program is given is such a
    path. ASCII on Windows, where `--project=` of such a folder does not open (the todo entry `windows-utf8-args`)."""
    # Resolved: the program answers with resolved paths, and /tmp of macOS is a link
    work = Path(temp_dir).resolve() / ("work" if sys.platform == "win32" else "Дым теста")
    work.mkdir()
    return work


def copy_sample(target: Path) -> Path:
    shutil.copytree(SAMPLE_DIR, target)
    return target


def run_player(exe: Path, *flags: str, timeout: float = RUN_TIMEOUT_SECONDS) -> subprocess.CompletedProcess:
    """A run that ends by itself."""
    try:
        return subprocess.run([str(exe), *flags], cwd=exe.parent, capture_output=True, text=True, errors="replace", timeout=timeout)
    except subprocess.TimeoutExpired:
        raise SmokeFailure(f"{exe.name} {' '.join(flags)} did not end in {timeout} s") from None


def copy_with_leftover(target: Path) -> Path:
    project = copy_sample(target)
    (project / LEFTOVER_CONFIG).write_bytes(LEFTOVER_SOURCE)
    return project


def check_leftover(client: BagiControlClient) -> None:
    """A leftover config is no finding of the project and nothing the start complains of."""
    checked = client.call("content_validate", {"project": True})
    check(not checked["errors"], f"content_validate of a project with {LEFTOVER_CONFIG.as_posix()}: {checked['errors']}")
    check_clean_log(client)


def check_cook(exe: Path, work: Path) -> None:
    """The cook of a project writes its content as the top layer, a config the engine does not read as it is."""
    project = copy_with_leftover(work / "cooked-project")
    out = work / "cooked"
    result = run_player(exe, f"--project={project}", f"--cook={out}", "--cook-verify", timeout=COOK_TIMEOUT_SECONDS)
    check(result.returncode == 0, f"the cook of the project exited with {result.returncode}:\n{result.stdout}{result.stderr}")
    layers = sorted(out.glob("layer*"), key=lambda layer: int(layer.name.removeprefix("layer")))
    check(bool(layers), f"the cook wrote no layer into {out}")
    top = layers[-1]
    leftover = top / LEFTOVER_CONFIG
    check(leftover.is_file() and leftover.read_bytes() == LEFTOVER_SOURCE, f"{top.name} does not hold {LEFTOVER_CONFIG.as_posix()} as it is")
    bindings = top / BINDINGS
    check(bindings.is_file() and bindings.read_bytes() == (project / BINDINGS).read_bytes(), f"{top.name} is not the project's layer: it has no {BINDINGS}")
    scenes = top / SCENE_CONFIG.with_suffix(".bin")
    check(scenes.is_file() and b"Level" in scenes.read_bytes(), f"{top.name} has no cooked scenes of the project")
    check(Path(SCRIPT).name.encode() in scenes.read_bytes(), f"the cooked scenes of {top.name} do not name {SCRIPT}")


def check_refused_folder(exe: Path, work: Path) -> None:
    folder = work / "no-project"
    folder.mkdir()
    result = run_player(exe, "--headless", f"--project={folder}")
    check(result.returncode == EXIT_NO_PROJECT and "project.xml" in result.stderr,
          f"a folder without project.xml: exit {result.returncode}, stderr {result.stderr!r}")


def build_has_editor(exe: Path, work: Path) -> bool:
    """Asks the build itself. Play counts as no editor only with the build's own Warning, so an editor build that stops entering the editor
    fails instead of skipping its scenarios."""
    session = AppSession()
    try:
        mode = session.launch(str(exe), project=str(copy_sample(work / "probe")), editor=True)["status"]["runMode"]
        if mode == "Editor":
            return True
        lines = [line["message"] for line in session.call("log_since", {"mark": 0})["lines"]]
    finally:
        session.close()
    check(mode == "Play" and any(NO_EDITOR_WARNING in line for line in lines), f"--editor started the run mode {mode}, and the log is {lines}")
    return False


def check_clean_log(client: BagiControlClient) -> None:
    log = client.call("log_since", {"mark": 0})
    check(not log["lines"] and not log["dropped"], f"the player logged: {log['lines']}")


def check_shown(client: BagiControlClient, scene: str, element: str) -> None:
    client.call("step", {"frames": 2})
    tree = client.call("ui_tree")
    check(tree["scene"] == scene and find_ui_element(tree, element) is not None, f"ui_tree does not show {element} of {scene}: {tree}")


def click(client: BagiControlClient, element: str, action: str) -> None:
    answer = client.call("ui_click", {"name": element})
    check(answer["action"] == action, f"the click on {element} answered {answer}")


def check_play(client: BagiControlClient, headless: bool) -> None:
    games = client.call("list_apps")
    check([game["name"] for game in games["apps"]] == ["Sample"], f"list_apps does not name the project: {games}")

    client.call("play")
    check(client.call("list_apps").get("active") == "Sample", "play did not start the project's game")
    check_shown(client, "Menu", "Play")
    click(client, "Play", "SamplePlay")
    check_shown(client, "Level", "Back")
    click(client, "Back", "SampleMenu")
    check_shown(client, "Menu", "Play")

    client.call("call_method", {"root": "app", "method": "ShowSceneNamed", "arguments": {"name": "Level"}})
    check_shown(client, "Level", "Back")
    client.call("stop")
    check_clean_log(client)


def checkout_files() -> dict[Path, bytes]:
    return {path: path.read_bytes() for folder in CHECKOUT_CONTENT for path in folder.rglob("*") if path.is_file()}


def check_checkout_unchanged(before: dict[Path, bytes], what: str) -> None:
    after = checkout_files()
    changed = sorted(str(path) for path in before.keys() | after.keys() if before.get(path) != after.get(path))
    check(not changed, f"{what} changed files of the checkout: {changed}")


def check_stamped(project: Path) -> None:
    """A save into the project leaves its manifest saying which engine wrote it."""
    manifest = ElementTree.parse(project / "project.xml").getroot()
    recorded = (manifest.get("engineVersion"), manifest.get("contentVersion"))
    check(recorded == (engine_version(), str(content_version())), f"{project.name}/project.xml records {recorded} after a save")


def turn_back(project: Path) -> dict[Path, bytes]:
    """Makes a copy of the sample an older project (manifest, scene file, node file) and answers its files as they then are."""
    current, older = (f'contentVersion="{version}"'.encode() for version in (content_version(), content_version() - 1))
    originals = {}
    for relative in (Path("project.xml"), SCENE_CONFIG, NODE_FILE):
        path = project / relative
        text = path.read_bytes()
        check(current in text, f"{relative} of the sample is not at content version {content_version()}")
        originals[relative] = text.replace(current, older)
        path.write_bytes(originals[relative])
    return originals


def check_migrated(client: BagiControlClient, project: Path, originals: dict[Path, bytes], in_editor: bool) -> None:
    """The open has migrated the project and kept the originals, and the game plays it. Outside the editor the game already runs."""
    backup = project / ".bagi-backup" / f"content-{content_version() - 1}"
    current = f'contentVersion="{content_version()}"'.encode()
    for relative, original in originals.items():
        check(current in (project / relative).read_bytes(), f"{relative} was not migrated")
        kept = backup / relative
        check(kept.is_file() and kept.read_bytes() == original, f"{kept} is not the original of {relative}")
    if in_editor:
        client.call("play")
    check_shown(client, "Menu", "Play")
    click(client, "Play", "SamplePlay")
    check_shown(client, "Level", "Back")
    if in_editor:
        client.call("stop")
    check_clean_log(client)


def node_value(client: BagiControlClient, node: str, component: str, field: str) -> object:
    return client.call("scene_get", {"node": node, "component": component, "path": field})["value"]


def script_lines(client: BagiControlClient, mark: int) -> list[str]:
    return [line["message"] for line in client.call("script_log", {"mark": mark})["lines"]]


def press_score(client: BagiControlClient) -> None:
    click(client, "Score", "SampleScore")
    client.call("step", {"frames": 2})


def check_flag(client: BagiControlClient, height: float, what: str) -> None:
    y = node_value(client, "Flag", "TransformComponent", "y")
    error = node_value(client, "Flag", "ScriptComponent", "error")
    check(y == height and error == "", f"{what}: the flag is at {y}, not {height}; the script's error is '{error}'")


def check_script(client: BagiControlClient, project: Path) -> None:
    """The script of the sample in the running game, and its hot reload after `script_write` and after an edit of the file from outside."""
    changed = project / SCRIPT
    source = changed.read_text(encoding="utf-8")
    line = f"step = {FLAG_STEP}"
    check(line in source, f"{SCRIPT} has no line '{line}' to change")
    before = checkout_files()

    scripts = client.call("script_list")["scripts"]
    check(scripts == [SCRIPT], f"script_list answered {scripts}")
    mark = client.call("script_log")["next"]
    client.call("play")
    check_shown(client, "Menu", "Play")
    click(client, "Play", "SamplePlay")
    check_shown(client, "Level", "Score")
    check(SCRIPT_STARTED in script_lines(client, mark), f"the script did not start: {script_lines(client, mark)}")

    home = node_value(client, "Flag", "TransformComponent", "y")
    press_score(client)
    check_flag(client, home - FLAG_STEP, "the first Score")
    press_score(client)
    press_score(client)
    check_shown(client, "Menu", "Play")
    click(client, "Play", "SamplePlay")
    check_shown(client, "Level", "Score")
    check_flag(client, home, "the third Score did not put the flag back")

    press_score(client)
    written = client.call("script_write", {"path": SCRIPT, "text": source.replace(line, f"step = {WRITTEN_STEP}")})
    check(written["swapped"] is True and written["created"] is False and "error" not in written, f"script_write of a running script answered {written}")
    check(Path(written["file"]).resolve() == changed, f"script_write wrote {written['file']}, not {changed}")
    client.call("step", {"frames": 2})
    check_flag(client, home - WRITTEN_STEP, "the written step, with the score kept")
    check_stamped(project)

    # The watcher may have delivered this already: files_apply then has nothing left to do
    changed.write_text(source.replace(line, f"step = {OUTSIDE_STEP}"), encoding="utf-8")
    client.call("files_rescan")
    client.call("files_apply")
    client.call("step", {"frames": 2})
    check_flag(client, home - OUTSIDE_STEP, "the step edited outside")

    client.call("stop")
    check_checkout_unchanged(before, "a script write")
    check_clean_log(client)


def check_counted(client: BagiControlClient, starts: int, what: str) -> None:
    """A Play up to the level of the sample, whose script counts its starts in `bagi.store`."""
    mark = client.call("script_log")["next"]
    client.call("play")
    check_shown(client, "Menu", "Play")
    click(client, "Play", "SamplePlay")
    check_shown(client, "Level", "Score")
    lines = script_lines(client, mark)
    check(f"starts: {starts}" in lines, f"{what}: the script printed {lines}, not the start number {starts}")
    client.call("stop")
    check_clean_log(client)


def check_store_kept(client: BagiControlClient, project: Path, user_folder: Path) -> None:
    """A process after the one that counted the first start reads its count. A client's Play keeps the test values: their file alone is in the person's
    folder, and `play.clearSaves` removes it."""
    check_counted(client, 2, "the second process")
    saves = [path.name for path in user_folder.rglob("*.save")]
    check(len(saves) == 1 and saves[0].endswith("-test.save"), f"{user_folder} holds {saves}, not the one file of the project's test values")
    check(not list(project.rglob("*.save")), f"a save file was written into {project}")
    client.call("editor_command", {"id": "play.clearSaves"})
    check(not list(user_folder.rglob("*.save")), "play.clearSaves left the save file")
    check_counted(client, 1, "after play.clearSaves")


def check_launched_play(exe: Path, work: Path) -> None:
    """An app that an agent launches straight into Play has no `play` to ask for the test values with: the launch keeps the whole run to them."""
    project = copy_sample(work / "launched")
    (project / SCRIPT).write_text(COUNTING_SOURCE, encoding="utf-8")
    user_folder = work / "launched-user"
    with mock.patch.dict(os.environ, {"BAGI_PACKAGE_USER_DIR": str(user_folder)}):
        session = AppSession()
        try:
            session.launch(str(exe), project=str(project), extra=["--play"])
            session.call("step", {"frames": 2})
            session.call("ui_click", {"name": "Play"})
            session.call("step", {"frames": 2})
            lines = [line["message"] for line in session.call("script_log")["lines"]]
        finally:
            session.close()
    check("starts: 1" in lines, f"the launched Play did not count its start: {lines}")
    saves = [path.name for path in user_folder.rglob("*.save")]
    check(len(saves) == 1 and saves[0].endswith("-test.save"), f"{user_folder} holds {saves}, not the one file of the project's test values")


def check_save(client: BagiControlClient, project: Path, node: str) -> None:
    """An edit of the canvas of `node` and a save write the project's scene file and nothing of the checkout."""
    client.call("step", {"frames": 2})
    before = checkout_files()
    client.call("scene_set", {"node": node, "component": "UICanvasComponent", "path": "referenceWidth", "value": EDITED_WIDTH})
    saved = client.call("scene_save")
    target = project / SCENE_CONFIG
    check(Path(saved["file"]).resolve() == target, f"scene_save wrote {saved['file']}, not {target}")
    check(f'referenceWidth="{EDITED_WIDTH}"' in target.read_text(encoding="utf-8"), f"{target} does not hold the edit")
    check_stamped(project)
    check_checkout_unchanged(before, "a save into the project")
    check_clean_log(client)


def recipe_calls() -> list[tuple[str, dict]]:
    """The calls of the guide topic `project` as (tool, arguments), so what runs here is the text an agent reads."""
    code = re.search(r"^```python\n(.*?)^```", bagi_guide.read("project", bagi_guide.LOCAL), re.DOTALL | re.MULTILINE)
    check(code is not None, "the guide topic project has no python block")
    return tool_calls(code[1])


def tool_calls(code: str) -> list[tuple[str, dict]]:
    """The calls of a python block of the guide as (control method, params)."""
    calls = [(line.value.func.id, {word.arg: ast.literal_eval(word.value) for word in line.value.keywords}) for line in ast.parse(code).body]
    # The tool says `component`; the control method it sends to keeps `type`
    return [(tool, {("type" if tool == "scene_add_component" and key == "component" else key): value for key, value in arguments.items()}) for tool, arguments in calls]


def make_recipe_project(folder: Path, calls: list[tuple[str, dict]]) -> list[tuple[str, dict]]:
    """Does what the recipe does before the program runs, and answers the calls that are left for the running one."""
    (made, new), (launched, _), *rest = calls
    check((made, launched) == ("project_new", "launch_app"), f"the recipe begins with {made} and {launched}")
    create_project(folder, **{key: value for key, value in new.items() if key != "folder"})
    shutil.copyfile(RECIPE_BINDINGS, folder / BINDINGS_FILE)
    return rest


def check_script_guide(client: BagiControlClient) -> None:
    """What `script_guide` makes of the real schema names what a first script needs, whole."""
    text = bagi_scripts.script_guide(client.call)
    missing = [line for line in ("- app: ", "- ActionEvent: ", "- ScriptComponent: ") if f"\n{line}" not in text]
    check(not missing, f"script_guide of the player has no lines {missing}")
    check(GUIDE_CUT_MARK not in text, "script_guide of the player is over its limit and cut")


def check_recipe(client: BagiControlClient, project: Path, calls: list[tuple[str, dict]]) -> None:
    """The tools of the recipe are named as the control methods and take their params, so each call goes to the program as written. Its script is
    the first of a project that has no script folder: `script_write` makes the file inside the project, and it runs."""
    folder = project / "assets" / "scripts"
    check(not folder.exists(), f"{folder} is there before the recipe writes its script")
    before = checkout_files()
    answers = {tool: client.call(tool, arguments) for tool, arguments in calls}

    written = answers["script_write"]
    target = project / dict(calls)["script_write"]["path"]
    check(written["created"] is True and "error" not in written, f"script_write of the recipe answered {written}")
    check(Path(written["file"]).resolve() == target and target.is_file(), f"script_write wrote {written['file']}, not {target}")
    checked = answers["content_validate"]
    check(not checked["errors"] and not checked["warnings"], f"content_validate of the recipe's screen: {checked}")
    check(answers["ui_click"]["action"] == "Greet", f"the click of the recipe answered {answers['ui_click']}")
    message = find_ui_element(answers["ui_tree"], "Message")
    check(message is not None and message["text"] == "Hello from a rule", f"the rule of the recipe did not set the text: {message}")
    button = find_ui_element(answers["ui_tree"], "Greet")
    check(button is not None and button["text"] == "Greets: 1", f"the script of the recipe did not count the press: {button}")
    check_checkout_unchanged(before, "the recipe")
    check_clean_log(client)
    check_script_guide(client)


def recipe_block(recipe: str, language: str) -> str:
    """The code block of a recipe of the guide topic `scripts`, so what runs here is the text an agent reads."""
    block = re.search(rf"^```{language}\n(.*?)^```", bagi_guide.read("scripts", bagi_guide.LOCAL, recipe), re.DOTALL | re.MULTILINE)
    check(block is not None, f"the recipe {recipe} has no {language} block")
    return block[1]


def shown(client: BagiControlClient, element: str) -> dict:
    client.call("step", {"frames": 2})
    tree = client.call("ui_tree")
    found = find_ui_element(tree, element)
    check(found is not None, f"ui_tree does not show {element}: {tree}")
    return found


def make_settings_project(folder: Path) -> None:
    """A new project with the theme file of the guide, which the program reads only when it starts."""
    create_project(folder, "Settings")
    (folder / THEMES).write_text(recipe_block("a-dark-theme-with-tokens", "xml"), encoding="utf-8")


def check_master(client: BagiControlClient, volume: float, muted: bool, what: str) -> None:
    level = client.call("audio_state")["levels"]["master"]
    check(abs(level["volume"] - volume) < 0.01 and level["muted"] is muted, f"{what}: the master level is {level}, not {volume} with muted {muted}")


def check_page(client: BagiControlClient, page: str, what: str) -> None:
    """A hidden page is still in the tree, so which one shows is said by `visible`."""
    visible = {name: shown(client, name)["visible"] for name in ("home", "settings")}
    check(visible == {name: name == page for name in visible}, f"{what}: the pages show as {visible}, not {page}")


def check_theme(client: BagiControlClient, mark: int, theme: str) -> None:
    lines = script_lines(client, mark)
    check(f"theme: {theme}" in lines, f"the script did not say the theme is {theme}: {lines}")


def check_settings(client: BagiControlClient, project: Path) -> None:
    """The settings screen recipes of the topic `scripts` on a new project, and a rule that calls `ui`."""
    before = checkout_files()
    canvas = {"node": "Screen", "component": "UICanvasComponent"}
    for recipe, path in (("a-settings-screen-the-pages", "elements"), ("a-settings-screen-the-controls", "elements[0].children[1].children")):
        for entry in json.loads(recipe_block(recipe, "json")):
            client.call("scene_list_insert", {**canvas, "path": path, "value": entry})
    written = client.call("script_write", {"path": SETTINGS_SCRIPT, "text": recipe_block("a-settings-screen-the-script", "luau")})
    check("error" not in written, f"script_write answered {written}")
    client.call("scene_add_component", {"node": "Screen", "type": "ScriptComponent"})
    client.call("scene_set", {"node": "Screen", "component": "ScriptComponent", "path": "script", "value": SETTINGS_SCRIPT})
    checked = client.call("content_validate")
    check(not checked["errors"] and not checked["warnings"], f"content_validate of the settings screen: {checked}")
    client.call("scene_save")

    client.call("doc_open", {"path": BINDINGS_FILE})
    rule = {"id": "OnName", "on": "ActionEvent", "when": "event.action == 'SaveName'", "call": "ui.SetVar", "args": "'saved', 'yes'"}
    client.call("doc_list_insert", {"document": f"config:{Path(BINDINGS_FILE).stem}", "path": "bindings", "value": rule})
    client.call("doc_save", {"document": f"config:{Path(BINDINGS_FILE).stem}"})

    mark = client.call("script_log")["next"]
    client.call("play")
    check_page(client, "home", "the start of the screen")
    check_theme(client, mark, "light")
    check_master(client, 0.7, False, "the start of the script")
    click(client, "OpenSettings", "ShowPage")
    check_page(client, "settings", "the button of the first page")

    check(shown(client, "Sound")["checked"] is True, "the script did not turn the sound on")
    for expected in (False, True):
        client.call("ui_click", {"name": "Sound"})
        sound = shown(client, "Sound")
        check(sound["checked"] is expected, f"a click did not flip the toggle to {expected}: {sound}")
        check_master(client, 0.7, not expected, "the sound toggle")

    check(abs(shown(client, "Volume")["fraction"] - 0.7) < 0.01, "the script did not set the volume")
    client.call("ui_click", {"name": "Volume", "at": 0.2})
    moved = shown(client, "Volume")["fraction"]
    check(moved < 0.5 and shown(client, "Volume")["fraction"] == moved, f"the slider did not move and stay: {moved}")
    check_master(client, moved, False, "the volume slider")

    client.call("ui_type", {"name": "NameField", "text": "Ada", "keys": ["Enter"]})
    greeting = shown(client, "Greeting")
    check(greeting["text"] == "Hello, Ada!", f"the label does not greet: {greeting}")

    mark = client.call("script_log")["next"]
    client.call("ui_click", {"name": "Dark"})
    check(shown(client, "Dark")["checked"] is True, "the switch did not turn the dark theme on")
    check_theme(client, mark, "dark")

    back = client.call("ui_back")
    check(back == {"taken": True}, f"Back on the settings page answered {back}")
    check_page(client, "home", "Back on the settings page")
    back = client.call("ui_back")
    check(back == {"taken": False}, f"Back on the first page answered {back}")

    error = node_value(client, "Screen", "ScriptComponent", "error")
    check(error == "", f"the settings script failed: {error}")
    client.call("stop")

    # The next Play takes the choices from the store, not from the levels as they were left
    client.call("audio_set", {"bus": "master", "volume": 1.0, "muted": True})
    mark = client.call("script_log")["next"]
    client.call("play")
    client.call("step", {"frames": 2})
    check_theme(client, mark, "dark")
    check_master(client, moved, False, "the second Play")
    client.call("stop")
    check_checkout_unchanged(before, "the settings screen")
    check_clean_log(client)


def check_game(client: BagiControlClient, project: Path) -> None:
    """The game of several scripts of the topic `scripts` on a new project: one script on two nodes with their own values, and a script of the rule that
    hears what each says it is and finds the label through a node it was given."""
    before = checkout_files()
    # The scripts first: a node's own values are checked against what the file declares
    for recipe, path in GAME_SCRIPTS.items():
        written = client.call("script_write", {"path": path, "text": recipe_block(recipe, "lua")})
        check("error" not in written, f"script_write answered {written}")
    for tool, arguments in tool_calls(recipe_block("a-game-of-several-scripts-the-nodes", "python")):
        client.call(tool, arguments)
    checked = client.call("content_validate")
    check(not checked["errors"] and not checked["warnings"], f"content_validate of the game: {checked}")

    client.call("play")
    check(shown(client, "Total")["text"] == "Total 0", f"the label at the start: {shown(client, 'Total')}")
    for button in ("DigGold", "DigGold", "DigGem"):
        client.call("ui_click", {"name": button})
        client.call("step", {"frames": 2})
    total = shown(client, "Total")["text"]
    check(total == "Total 7: Gem 1", f"two presses of the gold mine and one of the gem mine show {total!r}")
    for node in ("Score", "Gold", "Gem"):
        error = node_value(client, node, "ScriptComponent", "error")
        check(error == "", f"the script of {node} failed: {error}")
    client.call("stop")
    check_checkout_unchanged(before, "the game of several scripts")
    check_clean_log(client)


def check_chart(client: BagiControlClient, project: Path) -> None:
    """The two live chart recipes of the topic `scripts` on a new project."""
    before = checkout_files()
    canvas = {"node": "Screen", "component": "UICanvasComponent", "path": "elements"}
    for entry in json.loads(recipe_block("a-live-chart-the-element", "json")):
        client.call("scene_list_insert", {**canvas, "value": entry})
    written = client.call("script_write", {"path": CHART_SCRIPT, "text": recipe_block("a-live-chart-the-script", "luau")})
    check("error" not in written, f"script_write answered {written}")
    client.call("scene_add_component", {"node": "Screen", "type": "ScriptComponent"})
    client.call("scene_set", {"node": "Screen", "component": "ScriptComponent", "path": "script", "value": CHART_SCRIPT})
    checked = client.call("content_validate")
    check(not checked["errors"] and not checked["warnings"], f"content_validate of the chart: {checked}")
    client.call("scene_save")

    client.call("play")
    early = shown(client, "Population")["chart"]["series"]
    client.call("step", {"frames": 30, "dt": 1 / 60})
    chart = shown(client, "Population")["chart"]
    later = chart["series"]
    check([series["label"] for series in later] == ["Rabbits", "Foxes"], f"the chart lists other series: {chart}")
    check(all(now["count"] > then["count"] > 0 for then, now in zip(early, later)), f"the series do not grow: {early} then {later}")
    check(chart["y"]["min"] == 0 and chart["x"]["max"] == later[0]["last"]["x"], f"the axes do not follow the data: {chart}")
    check_chart_heat_map(client)
    check_chart_pointer(client)
    error = node_value(client, "Screen", "ScriptComponent", "error")
    check(error == "", f"the chart script failed: {error}")
    client.call("stop")
    check_checkout_unchanged(before, "the chart")
    check_clean_log(client)


def check_chart_heat_map(client: BagiControlClient) -> None:
    """The second panel of the recipe fills while the model runs."""
    early = shown(client, "Visits")["chart"]["heatmap"]
    check((early["data"], early["columns"], early["rows"], early["min"]) == ("visits", 24, 14, 0), f"the heat map is another one: {early}")
    check(early["max"] > 0, f"no cell of the heat map is set: {early}")
    # longer than a cycle of the model, so that it comes back to cells it has been in
    client.call("step", {"frames": 300, "dt": 1 / 60})
    later = shown(client, "Visits")["chart"]["heatmap"]
    check(later["max"] > early["max"], f"the heat map does not fill: {early} then {later}")


def check_chart_pointer(client: BagiControlClient) -> None:
    """The wheel and the pointer on the line chart of the recipe, as a person uses them."""
    element = shown(client, "Population")
    rect = element["outputRect"]
    middle = {"x": rect["x"] + rect["w"] / 2, "y": rect["y"] + rect["h"] / 2}
    whole = element["chart"]["x"]
    client.call("wheel_at", {**middle, "dy": 3})
    zoomed = shown(client, "Population")["chart"]
    check(zoomed["moved"] and zoomed["x"]["max"] - zoomed["x"]["min"] < whole["max"] - whole["min"], f"the wheel does not zoom: {whole} then {zoomed}")

    client.call("click_at", middle)
    pointer = shown(client, "Population")["chart"].get("pointer")
    check(pointer is not None, "no value under the pointer after a click on the chart")
    check(zoomed["x"]["min"] < pointer["x"] < zoomed["x"]["max"], f"the pointer is not on the shown range: {pointer} of {zoomed}")
    check([point["data"] for point in pointer["points"]] == ["rabbits", "foxes"], f"the pointer reads other series: {pointer}")


def check_new_project(client: BagiControlClient, project: Path) -> None:
    """What an agent does to make a 2D game in a project that has nothing yet, with no file written by hand."""
    before = checkout_files()
    library = project / SPRITE_LIBRARY
    check(not library.exists(), f"{library} is there before the first import")
    imported = client.call("asset_import", {"source": str(PICTURE), "name": "hero", "sprite": "hero"})
    check(imported["savedLibrary"] is True and library.is_file(), f"asset_import answered {imported} and left {library} unmade")
    spare = client.call("asset_import", {"source": str(PICTURE), "name": "spare"})["path"]

    client.call("scene_add_node", {"name": "World"})
    client.call("scene_add_component", {"node": "World", "type": "PhysicsWorld2DComponent"})
    client.call("scene_add_node", {"name": "Hero"})
    for component in ("TransformComponent", "RectComponent", "SpriteRendererComponent", "RigidBodyComponent", "BoxColliderComponent", "ScriptComponent"):
        client.call("scene_add_component", {"node": "Hero", "type": component})
    client.call("scene_set", {"node": "Hero", "component": "SpriteRendererComponent", "path": "spriteId", "value": "hero"})
    written = client.call("script_write", {"path": PUSH_SCRIPT, "text": PUSH_SOURCE})
    check("error" not in written, f"script_write answered {written}")
    client.call("scene_set", {"node": "Hero", "component": "ScriptComponent", "path": "script", "value": PUSH_SCRIPT})
    checked = client.call("content_validate")
    check(not checked["errors"], f"content_validate of the new app: {checked}")
    client.call("scene_save")

    home = node_value(client, "Hero", "TransformComponent", "x")
    client.call("play")
    client.call("step", {"frames": 30, "dt": 1 / 60})
    moved = node_value(client, "Hero", "TransformComponent", "x")
    error = node_value(client, "Hero", "ScriptComponent", "error")
    check(moved > home and error == "", f"the script did not push the body: x went from {home} to {moved}, its error is '{error}'")
    client.call("stop")

    expect_error("asset_in_use", lambda: client.call("asset_delete", {"path": imported["path"]}), "a delete of the picture the sprite shows")
    deleted = client.call("asset_delete", {"path": spare})
    check(deleted == {"path": spare, "lowerLayerShows": False} and not (project / spare).exists(), f"asset_delete answered {deleted}")
    check((project / imported["path"]).is_file(), f"{imported['path']} is gone")
    check_checkout_unchanged(before, "a new project")
    check_clean_log(client)


def check_status(client: BagiControlClient, expected: str) -> None:
    status = find_ui_element(client.call("ui_tree"), "Status")
    check(status is not None and status.get("text") == expected, f"Status does not say {expected!r}: {status}")


def press(client: BagiControlClient, element: str) -> None:
    client.call("ui_click", {"name": element})
    client.call("step", {"frames": 2})


def play_lanterns(client: BagiControlClient) -> None:
    press(client, "Press1")
    press(client, "Press3")
    check_status(client, "All five are lit, in 2 moves!")
    press(client, "Restart")
    check_status(client, "Light all five lanterns")


def text_of(client: BagiControlClient, element: str) -> str:
    found = find_ui_element(client.call("ui_tree"), element)
    check(found is not None, f"ui_tree has no {element}")
    return found["text"]


def steer_barrel(client: BagiControlClient) -> None:
    """One press towards the drop that lands next, when the barrel is not under it."""
    falling = [f"Drop{i}" for i in range(1, DROPS + 1) if node_value(client, f"Drop{i}", "QuadRendererComponent", "color.a")]
    if not falling:
        return
    drop = max(falling, key=lambda node: node_value(client, node, "TransformComponent", "y"))
    middles = [node_value(client, node, "TransformComponent", "x") + node_value(client, node, "RectComponent", "width") / 2 for node in (drop, "Barrel")]
    if abs(middles[0] - middles[1]) > 1:
        client.call("ui_click", {"name": "Left" if middles[0] < middles[1] else "Right"})


def play_rain_barrel(client: BagiControlClient) -> None:
    for _ in range(POLLS):
        if text_of(client, "Caught") == f"Caught {CAUGHT} / 10":
            break
        steer_barrel(client)
        client.call("step", PLAY_ON)
    check(text_of(client, "Caught") == f"Caught {CAUGHT} / 10" and text_of(client, "Missed") == "Missed 0 / 3",
          f"the steered barrel holds {text_of(client, 'Caught')!r}, {text_of(client, 'Missed')!r}")
    press(client, "Restart")
    check(text_of(client, "Caught") == "Caught 0 / 10", "Restart did not empty the barrel")


def listen_to_bells(client: BagiControlClient) -> list[str]:
    """Steps while the round is played and answers the bells that lit up in turn."""
    heard: list[str] = []
    lit = None
    for poll in range(POLLS):
        tree = client.call("ui_tree")
        now = next((bell for bell in (f"Bell{i}" for i in range(1, BELLS + 1)) if find_ui_element(tree, bell)["children"][0]["visible"]), None)
        # What is lit at the first look is the bell just pressed
        if poll and now is not None and now != lit:
            heard.append(now)
        lit = now
        if find_ui_element(tree, "Status")["text"] == "Your turn":
            return heard
        client.call("step", PLAY_ON)
    raise SmokeFailure(f"the bells never ended their round, heard {heard}")


def play_echo_bells(client: BagiControlClient) -> None:
    press(client, "Start")
    for round_number in range(1, BELL_ROUNDS + 1):
        heard = listen_to_bells(client)
        check(len(heard) == round_number, f"round {round_number} of the bells played {heard}")
        for bell in heard:
            press(client, bell)
    check_status(client, f"Listen: {BELL_ROUNDS + 1} of 6")


# How each template that is a game is played; `empty` has nothing to play
TEMPLATE_GAMES = {"lanterns": play_lanterns, "rain-barrel": play_rain_barrel, "echo-bells": play_echo_bells}


def check_template(client: BagiControlClient, template: str) -> None:
    """A project made from a game template is valid content and plays, in the Play run mode: no editor to draw, and no `play` to ask for."""
    checked = client.call("content_validate")
    check(not checked["errors"] and not checked["warnings"], f"content_validate of the template {template}: {checked}")
    client.call("step", {"frames": 2})
    TEMPLATE_GAMES[template](client)
    error = node_value(client, "Screen", "ScriptComponent", "error")
    check(error == "", f"the script of the template {template} failed: {error}")
    check_clean_log(client)


def click_item(client: BagiControlClient, **item: str) -> None:
    """A click on the one visible item of the editor's ImGui that imgui_find names."""
    matches = client.call("imgui_find", {**item, "kind": "item", "visibleOnly": True})["matches"]
    check(len(matches) == 1, f"{len(matches)} visible ImGui items match {item}, expected one")
    found = matches[0]
    client.call("imgui_input", {"events": [{"type": "click", "x": found["x"] + found["width"] / 2, "y": found["y"] + found["height"] / 2}]})


def new_app(client: BagiControlClient, target: Path, template: str) -> None:
    """File > New app... makes a project from the template a person sees as `template`; "Open after creating" is off, so no second
    program starts."""
    click_item(client, labelContains="##mainMenu")
    click_item(client, label="File")
    click_item(client, label="New app...")
    client.call("step", {"frames": 2})
    # ImGui reports no label for a combo: it is the unlabelled item right above the name field
    items = client.call("imgui_find", {"kind": "item", "window": "New App", "visibleOnly": True})["matches"]
    name_top = next(item["y"] for item in items if item["label"] == "##name")
    combo = max((item for item in items if not item["label"] and item["y"] < name_top), key=lambda item: item["y"])
    client.call("imgui_input", {"events": [{"type": "click", "x": combo["x"] + combo["width"] / 2, "y": combo["y"] + combo["height"] / 2}]})
    click_item(client, label=template)
    click_item(client, labelContains="##folder")
    client.call("imgui_input", {"events": [{"type": "key", "key": "A", "mods": ["ctrl"]}, {"type": "text", "text": str(target)}]})
    click_item(client, label="Open after creating")
    click_item(client, label="Create")
    client.call("step", {"frames": 2})
    check((target / "project.xml").is_file(), f"Create of the New app dialog made no project in {target}")
    check(not client.call("imgui_find", {"label": "Create"})["matches"], "the dialog stayed open after Create")
    check_clean_log(client)


def check_new_app(client: BagiControlClient, target: Path) -> None:
    new_app(client, target, "Lantern Row")
    manifest = ElementTree.parse(target / "project.xml").getroot()
    check((manifest.get("name"), manifest.get("startScene")) == ("My App", "Main"), f"the manifest of the new app: {manifest.attrib}")
    check((target / "assets" / "scripts" / "lanterns.luau").is_file(), "the new app has no script of its template")


def executable_argument() -> Path | None:
    """The executable run_smoke() will play, for the checks that start it without the control API."""
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--preset")
    parser.add_argument("--app")
    parser.add_argument("--root", type=Path)
    args, _ = parser.parse_known_args()
    if args.exe is None and args.preset and args.app:
        return preset_executable(args.preset, args.app, args.root)
    return args.exe


def main() -> int:
    exe = executable_argument()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = smoke_work_folder(temp_dir)
        # The player keeps what scripts store in the person's folder: no run of the smoke may touch the real one
        user_folder = work / "user"
        os.environ["BAGI_PACKAGE_USER_DIR"] = str(user_folder)
        editor_built = True  # without an executable nothing is played, and run_smoke() says so
        if exe is not None and exe.is_file():
            try:
                check_cook(exe.resolve(), work)
                check_refused_folder(exe.resolve(), work)
                check_launched_play(exe.resolve(), work)
                editor_built = build_has_editor(exe.resolve(), work)
            except (SmokeFailure, SessionError, ControlError) as error:
                print(f"FAILED (before the sessions): {error}")
                return EXIT_FAILED

        played = copy_sample(work / "played")
        saved = copy_sample(work / "saved")
        scripted = copy_sample(work / "scripted")
        counted = copy_sample(work / "counted")
        (counted / SCRIPT).write_text(COUNTING_SOURCE, encoding="utf-8")
        # A project that has no scenes of its own yet: the player's file shows, and the first save makes the project's
        bare = copy_sample(work / "bare")
        (bare / SCENE_CONFIG).unlink()
        (bare / "project.xml").write_text('<project name="Bare" startScene="NoProject"/>\n', encoding="utf-8")

        # The player migrates it in its own process: no Python it could start is there
        os.environ["BAGI_PYTHON"] = str(work / "no-python")
        older = copy_sample(work / "older")
        originals = turn_back(older)

        recipe = work / "recipe"
        calls = make_recipe_project(recipe, recipe_calls())

        fresh = work / "new-2d"
        create_project(fresh, "New 2D")

        settings = work / "settings"
        make_settings_project(settings)

        game = work / "game"
        create_project(game, "Mines")

        chart = work / "chart"
        create_project(chart, "Chart")

        editor = ["--manual-clock", "--editor"]
        # The migration is the player's own, on open, so it is checked without the editor too
        older_mode = editor if editor_built else ["--manual-clock", "--play"]
        games = [template for template in template_ids() if template != "empty"]
        if set(games) != set(TEMPLATE_GAMES):
            print(f"FAILED: the game templates are {games}, the smoke plays {sorted(TEMPLATE_GAMES)}")
            return EXIT_FAILED
        template_sessions = []
        for template in games:
            made = work / f"template-{template}"
            create_project(made, f"My {template}", template=template)
            template_sessions.append((f"template {template}", ["--manual-clock", "--play", f"--project={made}"], lambda client, headless, template=template: check_template(client, template)))

        sessions = [
            ("play", [*editor, f"--project={played}"], check_play),
            ("script", [*editor, f"--project={scripted}"], lambda client, headless: check_script(client, scripted)),
            ("store", [*editor, f"--project={counted}"], lambda client, headless: check_counted(client, 1, "the first process")),
            ("store after a restart", [*editor, f"--project={counted}"], lambda client, headless: check_store_kept(client, counted, user_folder)),
            ("save", [*editor, f"--project={saved}"], lambda client, headless: check_save(client, saved, "Screen")),
            ("first save", [*editor, f"--project={bare}"], lambda client, headless: check_save(client, bare, "Message")),
            ("guide recipe", [*editor, f"--project={recipe}"], lambda client, headless: check_recipe(client, recipe, calls)),
            ("settings recipe", [*editor, f"--project={settings}"], lambda client, headless: check_settings(client, settings)),
            ("game of several scripts", [*editor, f"--project={game}"], lambda client, headless: check_game(client, game)),
            ("chart recipe", [*editor, f"--project={chart}"], lambda client, headless: check_chart(client, chart)),
            ("new 2D project", [*editor, f"--project={fresh}"], lambda client, headless: check_new_project(client, fresh)),
            ("older project", [*older_mode, f"--project={older}"], lambda client, headless: check_migrated(client, older, originals, editor_built)),
            ("leftover config", [*older_mode, f"--project={copy_with_leftover(work / 'leftover')}"], lambda client, headless: check_leftover(client)),
            ("new app dialog", [*editor, f"--project={copy_sample(work / 'dialog')}"], lambda client, headless: check_new_app(client, work / "from-dialog")),
            *template_sessions,
        ]
        if not editor_built:
            for name, flags, _ in sessions:
                if "--editor" in flags:
                    print(f"{name}: SKIPPED, the build has no editor", flush=True)
            sessions = [session for session in sessions if "--editor" not in session[1]]
        return run_smoke(__doc__, sessions)


if __name__ == "__main__":
    sys.exit(main())
