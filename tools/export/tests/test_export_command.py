"""export.py: the commands of an export, the lines and exit codes the editor reads, cancel and run."""

import os
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

from export_support import TARGET, FakeGame, pe_file, tree, write
from fake_executable import write_executable
from test_data_project import make_project, windows_player
from test_package_app import FakeOtool, FakeSecurity, FakeTools, MacGame
from test_package_windows import FakeCook, imports_of

import export

SCRIPT = Path(export.__file__)
LIMIT_SECONDS = 20.0
posix_signal = pytest.mark.skipif(os.name == "nt", reason="on Windows Popen can only kill, there is no such signal to catch")


def wait_for(condition, what: str):
    deadline = time.monotonic() + LIMIT_SECONDS
    while not (result := condition()):
        assert time.monotonic() < deadline, f"timed out waiting for {what}"
        time.sleep(0.02)
    return result


def lines_of(capsys) -> list[str]:
    return capsys.readouterr().out.splitlines()


class FakeRunner:
    """Takes the commands of the steps and runs nothing; `codes` gives the exit code of the commands in order (then 0)."""

    def __init__(self, *codes: int):
        self.codes = list(codes)
        self.calls = []

    def __call__(self, command, cwd, env, cancel):
        self.calls.append((command, cwd))
        return self.codes.pop(0) if self.codes else 0


def build_arguments(game: FakeGame, *more: str, config: str = "debug") -> list[str]:
    return ["build", "--project", str(game.project), "--target", TARGET, "--config", config, *more]


# --- a project folder --------------------------------------------------------------------------------------


@pytest.fixture
def engine(tmp_path, monkeypatch) -> MacGame:
    """A fake engine checkout with a built player, which export.py takes for its own."""
    built = MacGame(tmp_path, preset="macos-debug-app", target="BagiPlayer")
    write(built.engine_root / "config" / "ApplicationConfig.xml", '<root mode="Editor"/>')
    monkeypatch.setattr(export, "ENGINE_DIR", built.project.resolve())
    return built


def project_arguments(folder: Path, *more: str) -> list[str]:
    return ["build", "--project", str(folder), "--config", "debug", *more]


def test_the_intel_app_of_a_project_folder_is_built_apart_and_named_after_its_processor(tmp_path, monkeypatch):
    built = MacGame(tmp_path, preset="macos-debug-app-x86_64", target="BagiPlayer")
    write(built.engine_root / "config" / "ApplicationConfig.xml", '<root mode="Editor"/>')
    monkeypatch.setattr(export, "ENGINE_DIR", built.project.resolve())
    project = make_project(tmp_path / "data", name="My Game")

    code = export.main(project_arguments(project, "--app", "--play", "--arch", "x86_64"), runner=lambda command, cwd, env, cancel: FakeTools()(command, cwd),
                       system="Darwin", otool=FakeOtool(executable="My Game"), security=FakeSecurity())

    assert code == 0
    assert (project / "dist" / "My Game-app" / "My Game-macos-x86_64.zip").is_file()


def test_a_project_folder_is_made_into_an_app_by_the_engines_player(tmp_path, capsys, engine):
    project = make_project(tmp_path / "data", name="My Game")
    tools = FakeTools()
    cwds = []

    def runner(command, cwd, env, cancel):
        cwds.append(cwd)
        return tools(command, cwd)

    code = export.main(project_arguments(project, "--app", "--play", "--zip-name", "mine.zip"), runner=runner, system="Darwin",
                       otool=FakeOtool(executable="My Game"), security=FakeSecurity())

    out = project.resolve() / "dist" / "My Game-app"
    build_dir = engine.project.resolve() / "build" / "export" / "macos-debug-app"
    assert code == 0
    assert lines_of(capsys)[-1] == f"== export ok: {out}"
    assert tools.calls[0][:5] == ["cmake", "--preset", "macos-debug", "-B", str(build_dir)]
    assert tools.calls[1] == ["cmake", "--build", str(build_dir), "--target", "BagiPlayer"]
    assert cwds[:2] == [engine.project.resolve()] * 2
    assert (out / "My Game.app" / "Contents" / "MacOS" / "My Game").is_file()
    assert (out / "mine.zip").is_file()


def test_on_windows_a_project_folder_is_made_into_an_app_from_the_build_without_the_editor(tmp_path, capsys, monkeypatch):
    built = windows_player(tmp_path, preset="windows-clang-release-play-app")
    monkeypatch.setattr(export, "ENGINE_DIR", built.project.resolve())
    project = make_project(tmp_path / "data", name="My Game")
    cook = FakeCook()
    commands = []

    def runner(command, cwd, env, cancel):
        commands.append(command)
        # The configure and the build are stood in for by the fake game, whose manifest is already there
        return 0 if command[0] == "cmake" else cook(command, cwd)

    code = export.main(["build", "--project", str(project), "--config", "release", "--app", "--play"], runner=runner, system="Windows",
                       imports=imports_of())

    out = project.resolve() / "dist" / "My Game-app"
    build_dir = built.project.resolve() / "build" / "export" / "windows-clang-release-play-app"
    output = lines_of(capsys)
    assert code == 0
    assert commands[0][:5] == ["cmake", "--preset", "windows-clang-release", "-B", str(build_dir)]
    assert "-DENGINE_STATIC_SDL=ON" in commands[0] and "-DBE_WITH_EDITOR=ON" not in commands[0]
    assert commands[1] == ["cmake", "--build", str(build_dir), "--target", "BagiPlayer"]
    assert (out / "My Game" / "My Game.exe").is_file() and (out / "My Game-windows-x64.zip").is_file()
    assert "Windows protected your PC" in output[-2]
    assert output[-1] == f"== export ok: {out}"


@pytest.mark.parametrize("system, app", [("Darwin", "My Game.app"), ("Windows", "My Game")])
def test_a_dry_run_of_a_project_folder_names_the_app_and_writes_nothing(tmp_path, capsys, engine, system, app):
    project = make_project(tmp_path / "data", name="My Game")
    before = (tree(project), tree(engine.project))

    code = export.main(project_arguments(project, "--app", "--play", "--dry-run"), system=system)

    output = lines_of(capsys)
    assert code == 0
    assert any(line.endswith("--target BagiPlayer") for line in output)
    assert f"would package BagiPlayer into {project.resolve() / 'dist' / 'My Game-app' / app} and its zip" in output
    assert (tree(project), tree(engine.project)) == before


def test_a_windows_icon_that_is_none_is_refused_before_any_command(tmp_path, capsys, engine):
    project = make_project(tmp_path / "data")
    (project / "windows").mkdir()
    # An executable is no icon, whatever its name says
    (project / "windows" / "AppIcon.ico").write_bytes(pe_file())
    runner = FakeRunner()

    code = export.main(project_arguments(project, "--app", "--play"), runner=runner, system="Windows")

    last = lines_of(capsys)[-1]
    assert code == 1
    assert "AppIcon.ico: no .ico file" in last
    assert runner.calls == []


@pytest.mark.parametrize("more, system, fields, reason", [
    (("--platform", "web", "--exclude-scene", "Level"), "Darwin", {}, "takes every scene"),
    (("--platform", "web", "--shader-dir", "{project}/cooked"), "Darwin", {}, "cooked by the export"),
    (("--platform", "web"), "Darwin", {"start_scene": "Shop"}, "is no scene"),
    (("--platform", "web", "--out", "{project}/assets/page"), "Darwin", {}, "inside the content folder"),
    (("--app", "--play"), "Linux", {}, "on macOS or Windows"),
    (("--app",), "Windows", {}, "add --app --play"),
    (("--app", "--play"), "Windows", {"name": "Con"}, "for a device"),
    ((), "Darwin", {}, "add --app --play"),
    (("--app",), "Darwin", {}, "add --app --play"),
    (("--app", "--play"), "Darwin", {"start_scene": "Shop"}, "is no scene"),
    (("--app", "--play"), "Darwin", {"name": "Player"}, "cannot be named"),
    (("--app", "--play", "--out", "{project}/assets/app"), "Darwin", {}, "inside the content folder"),
])
def test_what_no_app_can_be_made_of_is_refused_before_any_command(tmp_path, capsys, engine, more, system, fields, reason):
    project = make_project(tmp_path / "data", **fields)
    runner = FakeRunner()

    code = export.main(project_arguments(project, *(argument.format(project=project) for argument in more)), runner=runner, system=system)

    last = lines_of(capsys)[-1]
    assert code == 1
    assert last.startswith("== export failed: ")
    assert reason in last
    assert runner.calls == []


class PageRunner:
    """Does what the steps of a project's web page leave behind: the cook's folder and the player's page; `fail` is a word of the
    command that exits with an error."""

    def __init__(self, engine_dir: Path, fail: str = ""):
        self.engine_dir = engine_dir
        self.fail = fail
        self.calls = []

    def __call__(self, command, cwd, env, cancel) -> int:
        self.calls.append(command)
        if self.fail and self.fail in command:
            return 1
        if command[-1] == "BagiPlayerCook":
            write(self.engine_dir / "build" / "macos-release" / "cooked" / "BagiPlayer" / "layer0" / "config" / "shaders" / "X.shaderbin")
        if str(export.package_web.PACKAGE_SCRIPT) in command:
            page = Path(command[3])
            write(page / "index.html", "<title>BagiEngine</title>")
            write(page / "manifest.json", '{"game": "BagiPlayer", "threads": false, "files": {}}')
        return 0


@pytest.fixture
def page_engine(engine, tmp_path, monkeypatch) -> Path:
    """The fake engine with a desktop player, its web overlay and an installed Emscripten SDK."""
    root = engine.project.resolve()
    write(root / "build" / "macos-release" / "export" / "BagiPlayer.json", engine.manifest.read_text(encoding="utf-8"))
    write(root / "web" / "config" / "ApplicationConfig.xml", '<root renderer="A" fallbackRenderer="B"/>')
    for name in export.build_and_deploy.SDK_FILES:
        write(tmp_path / "emsdk" / name)
    return root


def web_arguments(project: Path, *more: str) -> list[str]:
    return ["build", "--project", str(project), "--config", "release", "--platform", "web", *more]


@pytest.mark.parametrize("system, host", [("Darwin", "macos-release"), ("Windows", "windows-clang-release")])
def test_a_project_folders_web_page_is_the_bare_player_with_the_project_beside_it(tmp_path, capsys, page_engine, system, host):
    project = make_project(tmp_path / "data", name="My Game")
    before = tree(project)
    runner = PageRunner(page_engine)
    write(page_engine / "build" / host / "export" / "BagiPlayer.json",
          (page_engine / "build" / "macos-release" / "export" / "BagiPlayer.json").read_text(encoding="utf-8"))
    write(page_engine / "build" / host / "cooked" / "BagiPlayer" / "layer0" / "config" / "shaders" / "X.shaderbin")

    code = export.main(web_arguments(project), runner=runner, system=system, emsdk_dir=tmp_path / "emsdk")

    out = project.resolve() / "dist" / "My Game-web-release"
    output = lines_of(capsys)
    assert code == 0, output
    assert output[-1] == f"== export ok: {out}"
    assert [line for line in output if line.startswith("== step")] == ["== step 1/3: configure", "== step 2/3: build", "== step 3/3: package"]
    cook_configure, cook, check, configure, build, package = runner.calls
    assert cook_configure == ["cmake", "--preset", host]
    assert cook[-1] == "BagiPlayerCook"
    assert check[0].endswith("BagiPlayer") and check[1].startswith("--project=") and check[-1] == "--cook-verify"
    build_dir = str(page_engine / "build" / "export" / "web-release-single-thread-player")
    assert configure[:5] == ["cmake", "--preset", "web-release-single-thread", "-B", build_dir]
    assert f"-DENGINE_WEB_SHADER_DIR={page_engine / 'build' / host / 'cooked' / 'BagiPlayer'}" in configure
    assert "-DBAGI_PLAYER_WEB_BARE=ON" in configure
    assert build == ["cmake", "--build", build_dir, "--target", "BagiPlayer"]
    assert package[2] == str(Path(build_dir) / "bin") and package[-3:] == ["--app", "BagiPlayer", "--single-thread"]
    assert (out / "project.data").is_file() and (out / "My Game-web.zip").is_file()
    assert {name: data for name, data in tree(project).items() if not name.startswith("dist")} == before


def test_a_dry_run_of_a_projects_web_page_names_the_commands_and_writes_nothing(tmp_path, capsys, page_engine):
    project = make_project(tmp_path / "data", name="My Game")
    before = (tree(project), tree(page_engine))

    code = export.main(web_arguments(project, "--dry-run"), system="Darwin", emsdk_dir=tmp_path / "no sdk")

    output = lines_of(capsys)
    assert code == 0, output
    commands = [line for line in output if line.startswith("$ ")]
    assert "--target BagiPlayerCook" in commands[1] and "-DBAGI_PLAYER_WEB_BARE=ON" in commands[2]
    assert f"would package BagiPlayer and the project into {project.resolve() / 'dist' / 'My Game-web-release'}" in output
    assert (tree(project), tree(page_engine)) == before


def test_a_projects_web_page_needs_the_sdk_before_any_command(tmp_path, capsys, page_engine):
    project = make_project(tmp_path / "data")
    runner = PageRunner(page_engine)

    code = export.main(web_arguments(project), runner=runner, system="Darwin", emsdk_dir=tmp_path / "no sdk")

    assert code == 1
    assert "Emscripten" in lines_of(capsys)[-1]
    assert runner.calls == []


def test_a_project_the_player_refuses_is_not_built_for_the_web(tmp_path, capsys, page_engine):
    project = make_project(tmp_path / "data")
    runner = PageRunner(page_engine, fail="--cook-verify")

    code = export.main(web_arguments(project), runner=runner, system="Darwin", emsdk_dir=tmp_path / "emsdk")

    assert code == 1
    assert "refused the project" in lines_of(capsys)[-1]
    assert not any("web-release-single-thread" in command for command in runner.calls)
    assert not (project / "dist").exists()


def test_a_project_folder_with_a_target_is_the_cmake_form(tmp_path, capsys):
    project = make_project(tmp_path / "data")

    code = export.main(["build", "--project", str(project), "--target", TARGET, "--config", "debug", "--dry-run"], system="Darwin")

    assert code == 0
    assert any(line.endswith(f"--target {TARGET}") for line in lines_of(capsys))


def test_a_folder_without_a_manifest_needs_a_target(tmp_path):
    with pytest.raises(SystemExit) as stopped:
        export.main(project_arguments(tmp_path, "--app", "--play"))

    assert stopped.value.code == 2


# --- commands ----------------------------------------------------------------------------------------------


@pytest.mark.parametrize("system, config, preset", [
    ("Darwin", "debug", "macos-debug"),
    ("Darwin", "release", "macos-release"),
    ("Windows", "release", "windows-clang-release"),
])
def test_a_dry_run_names_the_commands_of_the_host_and_writes_nothing(tmp_path, capsys, system, config, preset):
    project = tmp_path / "project"
    project.mkdir()

    code = export.main(["build", "--project", str(project), "--target", TARGET, "--config", config, "--dry-run"], system=system)

    output = lines_of(capsys)
    commands = [line.removeprefix("$ ") for line in output if line.startswith("$ ")]
    build_dir = str(project.resolve() / "build" / "export" / preset)
    assert code == 0
    assert len(commands) == 2
    assert f"cmake --preset {preset} -B {build_dir} -DENGINE_BUILD_TESTS=OFF" in commands[0]
    assert f"cmake --build {build_dir} --target {TARGET}" in commands[1]
    assert output[-1] == f"== export ok: {project.resolve() / 'dist' / f'{TARGET}-{config}'}"
    assert list(project.iterdir()) == []


def test_an_output_folder_below_the_home_folder_may_be_written_with_a_tilde(tmp_path, capsys, monkeypatch):
    home = tmp_path / "home"
    project = tmp_path / "project"
    home.mkdir()
    project.mkdir()
    monkeypatch.setenv("HOME", str(home))
    monkeypatch.setenv("USERPROFILE", str(home))

    code = export.main(["build", "--project", str(project), "--target", TARGET, "--config", "debug", "--out", "~/packaged", "--dry-run"],
                       system="Darwin")

    assert code == 0
    assert lines_of(capsys)[-1] == f"== export ok: {home.resolve() / 'packaged'}"


def test_another_host_needs_a_preset(tmp_path, capsys):
    game = FakeGame(tmp_path)

    assert export.main(build_arguments(game, "--dry-run"), system="Linux") == 1
    assert lines_of(capsys)[-1].startswith("== export failed: no export preset for Linux")

    assert export.main(build_arguments(game, "--dry-run", "--preset", "mine"), system="Linux") == 0
    assert any("--preset mine " in line for line in lines_of(capsys))


def test_a_build_runs_its_steps_in_the_project_and_ends_with_the_package(tmp_path, capsys):
    game = FakeGame(tmp_path, preset="macos-debug")
    runner = FakeRunner()

    code = export.main(build_arguments(game), runner=runner, system="Darwin")

    out = game.project.resolve() / "dist" / f"{TARGET}-debug"
    output = lines_of(capsys)
    assert code == 0
    assert [line for line in output if line.startswith("== ")] == [
        "== step 1/3: configure", "== step 2/3: build", "== step 3/3: package", f"== export ok: {out}"]
    assert output[-1] == f"== export ok: {out}"
    assert [command[:2] for command, _ in runner.calls] == [["cmake", "--preset"], ["cmake", "--build"]]
    assert {cwd for _, cwd in runner.calls} == {game.project.resolve()}
    assert (out / "bagi-package.txt").is_file()


@pytest.mark.parametrize("codes, step, runs", [((1,), "configure", 1), ((0, 2), "build", 2)])
def test_a_failed_step_ends_the_export_and_is_named(tmp_path, capsys, codes, step, runs):
    game = FakeGame(tmp_path, preset="macos-debug")
    runner = FakeRunner(*codes)

    code = export.main(build_arguments(game), runner=runner, system="Darwin")

    assert code == 1
    assert lines_of(capsys)[-1] == f"== export failed: {step} failed with exit code {codes[-1]}"
    assert len(runner.calls) == runs
    assert not (game.project / "dist").exists()


def test_a_missing_cmake_is_named(tmp_path, capsys, monkeypatch):
    game = FakeGame(tmp_path)
    monkeypatch.setenv("PATH", str(tmp_path))

    assert export.main(build_arguments(game), system="Darwin") == 1

    assert lines_of(capsys)[-1] == "== export failed: cmake is not on PATH"


@pytest.mark.parametrize("arguments", [
    ["build", "--project", ".", "--config", "debug"],
    ["build", "--exe", "game", "--target", TARGET, "--config", "debug"],
    ["build", "--exe", "game", "--project", ".", "--config", "debug"],
    ["build", "--exe", "game"],
    ["run"],
])
def test_a_wrong_command_line_exits_with_usage(arguments):
    with pytest.raises(SystemExit) as stopped:
        export.main(arguments)

    assert stopped.value.code == 2


# --- the web player of the editor's app --------------------------------------------------------------------


@pytest.fixture
def player_engine(page_engine, engine) -> Path:
    """`page_engine` with the web overlay in the content root the built editor names."""
    write(engine.engine_root / "web" / "config" / "ApplicationConfig.xml", '<root renderer="WebGpu" mode="Play"/>')
    return page_engine


def player_arguments(root: Path, *more: str, config: str = "debug") -> list[str]:
    return ["build", "--project", str(root), "--target", "BagiPlayer", "--config", config, "--app", "--web-player", *more]


def test_the_editors_app_is_given_the_bare_release_player_as_a_page_without_compressed_copies(tmp_path, capsys, player_engine):
    page, tools = PageRunner(player_engine), FakeTools()

    def runner(command, cwd, env, cancel):
        return page(command, cwd, env, cancel) or tools(command, cwd)

    code = export.main(player_arguments(player_engine), runner=runner, system="Darwin", emsdk_dir=tmp_path / "emsdk",
                       otool=FakeOtool(executable="BagiPlayer"), security=FakeSecurity())

    output = lines_of(capsys)
    assert code == 0, output
    assert [line for line in output if line.startswith("== step")] == ["== step 1/3: configure", "== step 2/3: build", "== step 3/3: package"]
    app_build, cook_configure, cook, configure, build, package = page.calls[1:7]
    assert app_build[:2] == ["cmake", "--build"] and app_build[2].endswith("macos-debug-app")
    assert cook_configure == ["cmake", "--preset", "macos-release"]
    assert cook[-1] == "BagiPlayerCook"
    build_dir = str(player_engine / "build" / "export" / "web-release-single-thread-player")
    assert configure[:5] == ["cmake", "--preset", "web-release-single-thread", "-B", build_dir]
    assert "-DBAGI_PLAYER_WEB_BARE=ON" in configure
    assert build == ["cmake", "--build", build_dir, "--target", "BagiPlayer"]
    assert package[-4:] == ["--app", "BagiPlayer", "--single-thread", "--no-compressed"]
    carried = player_engine / "dist" / "BagiPlayer-app" / "BagiEngine.app" / "Contents" / "Resources" / "web-player"
    assert (carried / "page" / "index.html").is_file() and (carried / "ApplicationConfig.xml").is_file()


def test_a_dry_run_with_the_web_player_names_its_build_and_writes_nothing(tmp_path, capsys, player_engine):
    before = tree(player_engine)

    code = export.main(player_arguments(player_engine, "--dry-run"), system="Darwin", emsdk_dir=tmp_path / "no sdk")

    output = lines_of(capsys)
    assert code == 0, output
    commands = [line for line in output if line.startswith("$ ")]
    assert any(line.endswith("--target BagiPlayerCook") for line in commands)
    assert any("web-release-single-thread" in line and "-DBAGI_PLAYER_WEB_BARE=ON" in line for line in commands)
    assert tree(player_engine) == before


@pytest.mark.parametrize("system, sdk, reason", [("Darwin", "no sdk", "Emscripten"), ("Windows", "emsdk", "macOS app's")])
def test_a_web_player_that_cannot_be_made_is_refused_before_any_command(tmp_path, capsys, player_engine, system, sdk, reason):
    runner = FakeRunner()

    code = export.main(player_arguments(player_engine), runner=runner, system=system, emsdk_dir=tmp_path / sdk, security=FakeSecurity())

    assert code == 1
    assert reason in lines_of(capsys)[-1]
    assert runner.calls == []


@pytest.mark.parametrize("project, target", [("other", "BagiPlayer"), ("engine", TARGET)])
def test_only_the_engines_player_is_given_the_web_player(tmp_path, capsys, player_engine, project, target):
    folder = player_engine if project == "engine" else tmp_path

    with pytest.raises(SystemExit) as refused:
        export.main(["build", "--project", str(folder), "--target", target, "--config", "release", "--app", "--web-player"])

    assert refused.value.code == 2
    assert "--web-player is the engine's editor" in capsys.readouterr().err


# --- --exe -------------------------------------------------------------------------------------------------


def built_executable(tmp_path: Path) -> tuple[Path, Path]:
    project = tmp_path / "project"
    build = tmp_path / "elsewhere" / "build"
    write(project / "CMakePresets.json")
    write(build / "CMakeCache.txt", f"# cache\nCMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_HOME_DIRECTORY:INTERNAL={project.as_posix()}\n")
    return project, write(build / "bin" / TARGET)


def test_an_executable_names_its_project_and_target_through_the_cache(tmp_path, capsys):
    project, executable = built_executable(tmp_path)

    assert export.main(["build", "--exe", str(executable), "--config", "release", "--dry-run"], system="Darwin") == 0

    output = lines_of(capsys)
    assert any(line.endswith(f"--target {TARGET}") for line in output)
    assert output[-1] == f"== export ok: {project.resolve() / 'dist' / f'{TARGET}-release'}"


@pytest.mark.parametrize("break_it, reason", [
    (lambda executable: (executable.parents[1] / "CMakeCache.txt").unlink(), "no CMakeCache.txt above"),
    (lambda executable: write(executable.parent / "bagi-package.txt"), "exported package"),
    (lambda executable: executable.unlink(), "no executable"),
])
def test_an_executable_that_is_not_of_a_build_cannot_export(tmp_path, capsys, break_it, reason):
    _, executable = built_executable(tmp_path)
    break_it(executable)

    assert export.main(["build", "--exe", str(executable), "--config", "debug", "--dry-run"], system="Darwin") == 1

    last = lines_of(capsys)[-1]
    assert last.startswith("== export failed: ") and reason in last


# --- cancel ------------------------------------------------------------------------------------------------


# A program that starts another and waits: a build tool and its compiler. `own_group` is how ninja starts a compiler
PARENT = """
import os, signal, subprocess, sys, time
if "{ignores}" == "True":
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"], start_new_session={own_group})
with open({pids!r} + ".tmp", "w") as stream:
    stream.write(f"{{os.getpid()}} {{child.pid}}")
os.replace({pids!r} + ".tmp", {pids!r})
time.sleep(60)
"""


def parent_source(pids: Path, *, own_group=False, ignores=False) -> str:
    return PARENT.format(pids=str(pids), own_group=own_group, ignores=ignores)


def alive(pid: int) -> bool:
    if os.name == "nt":
        listing = subprocess.run(["tasklist", "/NH", "/FI", f"PID eq {pid}"], capture_output=True, text=True)
        return str(pid) in listing.stdout.split()
    state = subprocess.run(["ps", "-o", "state=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
    return bool(state) and not state.startswith("Z")


def read_pids(path: Path) -> list[int]:
    wait_for(path.is_file, "the fake processes to start")
    return [int(pid) for pid in path.read_text().split()]


@pytest.mark.parametrize("own_group, ignores", [(False, False), (True, True)],
                         ids=["a tree that obeys", "a grandchild in its own group under a parent that ignores the signal"])
def test_a_cancel_ends_the_child_and_what_it_started(tmp_path, monkeypatch, own_group, ignores):
    monkeypatch.setattr(export, "KILL_GRACE_SECONDS", 0.5)
    pids = tmp_path / "pids"
    cancel = export.Cancel()

    def cancel_once_both_run():
        read_pids(pids)
        cancel.request()

    canceller = threading.Thread(target=cancel_once_both_run)
    canceller.start()
    command = [sys.executable, "-c", parent_source(pids, own_group=own_group, ignores=ignores)]

    with pytest.raises(export.Cancelled):
        export.run_child(command, tmp_path, dict(os.environ), cancel)

    canceller.join()
    for pid in read_pids(pids):
        wait_for(lambda: not alive(pid), f"process {pid} to be gone")


def script_with_fake_cmake(tmp_path: Path, cmake_source: str, *more: str, **popen) -> tuple[subprocess.Popen, FakeGame]:
    """The real script over a fake game, with a `cmake` on PATH that runs `cmake_source`."""
    game = FakeGame(tmp_path)
    tools = tmp_path / "tools"
    write_executable(tools / "cmake", cmake_source)
    env = dict(os.environ, PATH=os.pathsep.join([str(tools), os.environ["PATH"]]))
    command = [sys.executable, str(SCRIPT), *build_arguments(game, "--preset", "preset", *more)]
    return subprocess.Popen(command, env=env, stdout=subprocess.PIPE, text=True, **popen), game


@pytest.mark.parametrize("how", ["line", "end of input", pytest.param("terminate", marks=posix_signal), pytest.param("interrupt", marks=posix_signal)])
def test_the_script_gives_up_when_told_to(tmp_path, how):
    pids = tmp_path / "pids"
    flag = ["--cancel-on-stdin-close"] if how in ("line", "end of input") else []
    script, game = script_with_fake_cmake(tmp_path, parent_source(pids), *flag, stdin=subprocess.PIPE)
    try:
        started = read_pids(pids)
        if how == "line":
            script.stdin.write("cancel\n")
            script.stdin.flush()
        elif how == "end of input":
            script.stdin.close()
        else:
            script.send_signal(signal.SIGTERM if how == "terminate" else signal.SIGINT)

        script.wait(timeout=LIMIT_SECONDS)

        assert script.returncode == 3
        assert script.stdout.read().splitlines()[-1] == "== export cancelled"
        for pid in started:
            wait_for(lambda: not alive(pid), f"process {pid} to be gone")
        assert not (game.project / "dist").exists()
    finally:
        script.kill()
        script.wait()


def test_a_run_by_hand_with_no_input_is_not_cancelled(tmp_path):
    script, game = script_with_fake_cmake(tmp_path, "print('fake cmake', flush=True)", stdin=subprocess.DEVNULL)

    output, _ = script.communicate(timeout=LIMIT_SECONDS)

    lines = output.splitlines()
    assert script.returncode == 0, output
    assert lines[-1].startswith("== export ok: ")
    # What the script says before a child comes before what the child says, also through a pipe
    assert lines.index("== step 1/3: configure") < lines.index("fake cmake") < lines.index("== step 2/3: build")


# --- run ---------------------------------------------------------------------------------------------------


def test_run_refuses_a_folder_that_is_no_package(tmp_path, capsys):
    write(tmp_path / TARGET)

    assert export.main(["run", "--dir", str(tmp_path)]) == 1

    assert lines_of(capsys)[-1].startswith("== export failed: ")


@pytest.mark.parametrize("marker", ["Missing\n", "../Game\n", "\n"])
def test_run_starts_only_a_file_of_the_package(tmp_path, capsys, marker):
    write(tmp_path / TARGET)
    write(tmp_path / "package" / "bagi-package.txt", marker)

    assert export.main(["run", "--dir", str(tmp_path / "package")]) == 1

    assert "names no executable" in lines_of(capsys)[-1]


def test_run_starts_the_game_in_its_folder_and_does_not_wait_for_it(tmp_path):
    package = tmp_path / "package"
    report = tmp_path / "report"
    game = write_executable(package / TARGET, f"""import os, sys, time
with open({str(report)!r} + ".tmp", "w") as stream:
    stream.write("\\n".join([str(os.getpid()), os.getcwd(), *sys.argv[1:]]))
os.replace({str(report)!r} + ".tmp", {str(report)!r})
print("the game talks")
time.sleep(60)
""")
    write(package / "bagi-package.txt", game.name + "\n")

    # Returns while the game still runs, and the game's output is not the script's
    result = subprocess.run([sys.executable, str(SCRIPT), "run", "--dir", str(package)], capture_output=True, text=True, timeout=LIMIT_SECONDS)

    wait_for(report.is_file, "the game to start")
    pid, cwd, *arguments = report.read_text().splitlines()
    try:
        assert result.returncode == 0, result.stdout
        assert result.stdout.splitlines() == [f"== export ok: {package.resolve()}"]
        assert Path(cwd) == package.resolve()
        assert arguments == ["--play"]
        assert alive(int(pid))
    finally:
        os.kill(int(pid), signal.SIGTERM if os.name == "nt" else signal.SIGKILL)  # any signal kills at once on Windows
