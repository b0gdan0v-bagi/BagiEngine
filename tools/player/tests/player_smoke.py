"""Control smoke test of BagiPlayer (the ctest entry BagiPlayerControlSmoke, `be_add_game_control_tests`).

The real executable on copies of the sample project in a temp folder: the cook of a project, the refusal of a folder that is none, the play of the
sample in the headless editor and the saves of the editor, which go into the project and never into the checkout, and the recipe of the MCP guide
topic `project` on a new project. No session leaves a Warning or Error in the log. Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (the executable is not built).
"""

import argparse
import ast
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control" / "tests"))

import bagi_guide  # noqa: E402
from bagi_control_client import BagiControlClient  # noqa: E402
from bagi_project import BINDINGS_FILE, create_project  # noqa: E402
from game_process import preset_executable  # noqa: E402
from smoke import EXIT_FAILED, SmokeFailure, check, find_ui_element, run_smoke  # noqa: E402

PLAYER_DIR = ENGINE_DIR / "tools" / "player"
SAMPLE_DIR = PLAYER_DIR / "projects" / "sample"
CHECKOUT_CONTENT = [ENGINE_DIR / "config", PLAYER_DIR / "config", SAMPLE_DIR]  # what no editor session on a copy may write
SCENE_CONFIG = Path("config") / "SceneConfig.xml"
BINDINGS = Path("config") / "SampleBindings.xml"
RECIPE_BINDINGS = ENGINE_DIR / "tools" / "control" / "guide" / "project-bindings.xml"
EDITED_WIDTH = 1000  # a referenceWidth that neither scene file holds
EXIT_NO_PROJECT = 2  # kProjectExitUsage
RUN_TIMEOUT_SECONDS = 60.0  # of a run with no control API: a cook, a refused start


def copy_sample(target: Path) -> Path:
    shutil.copytree(SAMPLE_DIR, target)
    return target


def run_player(exe: Path, *flags: str) -> subprocess.CompletedProcess:
    """A run that ends by itself."""
    try:
        return subprocess.run([str(exe), *flags], cwd=exe.parent, capture_output=True, text=True, errors="replace", timeout=RUN_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired:
        raise SmokeFailure(f"{exe.name} {' '.join(flags)} did not end in {RUN_TIMEOUT_SECONDS} s") from None


def check_cook(exe: Path, work: Path) -> None:
    """The cook of a project writes its content as the top layer."""
    project = copy_sample(work / "cooked-project")
    out = work / "cooked"
    result = run_player(exe, f"--project={project}", f"--cook={out}", "--cook-verify")
    check(result.returncode == 0, f"the cook of the project exited with {result.returncode}:\n{result.stdout}{result.stderr}")
    layers = sorted(out.glob("layer*"), key=lambda layer: int(layer.name.removeprefix("layer")))
    check(bool(layers), f"the cook wrote no layer into {out}")
    top = layers[-1]
    bindings = top / BINDINGS
    check(bindings.is_file() and bindings.read_bytes() == (project / BINDINGS).read_bytes(), f"{top.name} is not the project's layer: it has no {BINDINGS}")
    scenes = top / SCENE_CONFIG.with_suffix(".bin")
    check(scenes.is_file() and b"Level" in scenes.read_bytes(), f"{top.name} has no cooked scenes of the project")


def check_refused_folder(exe: Path, work: Path) -> None:
    folder = work / "no-project"
    folder.mkdir()
    result = run_player(exe, "--headless", f"--project={folder}")
    check(result.returncode == EXIT_NO_PROJECT and "project.xml" in result.stderr,
          f"a folder without project.xml: exit {result.returncode}, stderr {result.stderr!r}")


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
    games = client.call("list_games")
    check([game["name"] for game in games["games"]] == ["Sample"], f"list_games does not name the project: {games}")

    client.call("play")
    check(client.call("list_games").get("active") == "Sample", "play did not start the project's game")
    check_shown(client, "Menu", "Play")
    click(client, "Play", "SamplePlay")
    check_shown(client, "Level", "Back")
    click(client, "Back", "SampleMenu")
    check_shown(client, "Menu", "Play")

    client.call("call_method", {"root": "game", "method": "ShowSceneNamed", "arguments": {"name": "Level"}})
    check_shown(client, "Level", "Back")
    client.call("stop")
    check_clean_log(client)


def checkout_files() -> dict[Path, bytes]:
    return {path: path.read_bytes() for folder in CHECKOUT_CONTENT for path in folder.rglob("*") if path.is_file()}


def check_save(client: BagiControlClient, project: Path, node: str) -> None:
    """An edit of the canvas of `node` and a save write the project's scene file and nothing of the checkout."""
    client.call("step", {"frames": 2})
    before = checkout_files()
    client.call("scene_set", {"node": node, "component": "UICanvasComponent", "path": "referenceWidth", "value": EDITED_WIDTH})
    saved = client.call("scene_save")
    target = project / SCENE_CONFIG
    check(Path(saved["file"]).resolve() == target, f"scene_save wrote {saved['file']}, not {target}")
    check(f'referenceWidth="{EDITED_WIDTH}"' in target.read_text(encoding="utf-8"), f"{target} does not hold the edit")
    after = checkout_files()
    changed = sorted(str(path) for path in before.keys() | after.keys() if before.get(path) != after.get(path))
    check(not changed, f"a save into the project changed files of the checkout: {changed}")
    check_clean_log(client)


def recipe_calls() -> list[tuple[str, dict]]:
    """The calls of the guide topic `project` as (tool, arguments), so what runs here is the text an agent reads."""
    code = re.search(r"^```python\n(.*?)^```", bagi_guide.read("project", bagi_guide.LOCAL), re.DOTALL | re.MULTILINE)
    check(code is not None, "the guide topic project has no python block")
    return [(line.value.func.id, {word.arg: ast.literal_eval(word.value) for word in line.value.keywords}) for line in ast.parse(code[1]).body]


def make_recipe_project(folder: Path, calls: list[tuple[str, dict]]) -> list[tuple[str, dict]]:
    """Does what the recipe does before the program runs, and answers the calls that are left for the running one."""
    (made, new), (launched, _), *rest = calls
    check((made, launched) == ("project_new", "launch_game"), f"the recipe begins with {made} and {launched}")
    create_project(folder, **{key: value for key, value in new.items() if key != "folder"})
    shutil.copyfile(RECIPE_BINDINGS, folder / BINDINGS_FILE)
    return rest


def check_recipe(client: BagiControlClient, calls: list[tuple[str, dict]]) -> None:
    """The tools of the recipe are named as the control methods and take their params, so each call goes to the program as written."""
    answers = {tool: client.call(tool, arguments) for tool, arguments in calls}
    checked = answers["content_validate"]
    check(not checked["errors"] and not checked["warnings"], f"content_validate of the recipe's screen: {checked}")
    check(answers["ui_click"]["action"] == "Greet", f"the click of the recipe answered {answers['ui_click']}")
    message = find_ui_element(answers["ui_tree"], "Message")
    check(message is not None and message["text"] == "Hello from a rule", f"the rule of the recipe did not set the text: {message}")
    check_clean_log(client)


def executable_argument() -> Path | None:
    """The executable run_smoke() will play, for the checks that start it without the control API."""
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--preset")
    parser.add_argument("--game")
    parser.add_argument("--root", type=Path)
    args, _ = parser.parse_known_args()
    if args.exe is None and args.preset and args.game:
        return preset_executable(args.preset, args.game, args.root)
    return args.exe


def main() -> int:
    exe = executable_argument()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = Path(temp_dir).resolve()  # the player answers with resolved paths, and /tmp of macOS is a link
        if exe is not None and exe.is_file():
            try:
                check_cook(exe.resolve(), work)
                check_refused_folder(exe.resolve(), work)
            except SmokeFailure as error:
                print(f"FAILED (without the control API): {error}")
                return EXIT_FAILED

        played = copy_sample(work / "played")
        saved = copy_sample(work / "saved")
        # A project that has no scenes of its own yet: the player's file shows, and the first save makes the project's
        bare = copy_sample(work / "bare")
        (bare / SCENE_CONFIG).unlink()
        (bare / "project.xml").write_text('<project name="Bare" startScene="NoProject"/>\n', encoding="utf-8")

        recipe = work / "recipe"
        calls = make_recipe_project(recipe, recipe_calls())

        editor = ["--manual-clock", "--editor"]
        return run_smoke(__doc__, [
            ("play", [*editor, f"--project={played}"], check_play),
            ("save", [*editor, f"--project={saved}"], lambda client, headless: check_save(client, saved, "Screen")),
            ("first save", [*editor, f"--project={bare}"], lambda client, headless: check_save(client, bare, "Message")),
            ("guide recipe", [*editor, f"--project={recipe}"], lambda client, headless: check_recipe(client, calls)),
        ])


if __name__ == "__main__":
    sys.exit(main())
