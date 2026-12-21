"""`migrate.py` against a fake `BagiMigrate` and a fake `cmake`: which program it runs, when it builds one, and the `--diff`.
The migration itself is C++ and its tests are gtest (`tests/BECore/Migration*Test.cpp`)."""

import os
import sys
from pathlib import Path

import pytest

import migrate

pytestmark = pytest.mark.skipif(os.name == "nt", reason="the fakes are scripts with a shebang line")

VERSION = 5

# Says its version; else records its arguments and, with --out, writes one changed file there
PROGRAM = """#!{python}
import json, sys
from pathlib import Path
if sys.argv[1:] == ["--print-content-version"]:
    print({version})
    sys.exit(0)
with open({log!r}, "a") as log:
    log.write(json.dumps([{name!r}, sys.argv[1:]]) + "\\n")
if "--out" in sys.argv:
    out = Path(sys.argv[sys.argv.index("--out") + 1])
    (out / "config").mkdir(parents=True)
    (out / "config" / "A.xml").write_text('<node contentVersion="5"/>\\n')
    print("config/A.xml: 4 to 5 (step): 1 element")
print("migrate: 1 content file: done")
sys.exit({code})
"""


def write_script(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    path.chmod(0o755)
    return path


class Tree:
    """A game that carries the engine as `engine/`, with a root of its own for every content the wrapper looks at."""

    def __init__(self, base: Path) -> None:
        self.game = base / "game"
        self.engine = self.game / "engine"
        self.content = base / "content"
        self.log = base / "calls.log"
        header = self.engine / migrate.CONTENT_VERSION_HEADER
        header.parent.mkdir(parents=True)
        header.write_text(f"inline constexpr uint32_t kContentVersion = {VERSION};\n")
        (self.game / "CMakeLists.txt").write_text("")
        self.content.mkdir()

    def program(self, root: Path, preset: str, version: int = VERSION, code: int = 0, age: int = 0) -> Path:
        path = root / "build" / preset / "bin" / migrate.EXECUTABLE
        write_script(path, self.text(f"{root.name}/{preset}", version, code))
        os.utime(path, (1000 - age, 1000 - age))
        return path

    def text(self, name: str, version: int = VERSION, code: int = 0) -> str:
        return PROGRAM.format(python=sys.executable, version=version, log=str(self.log), name=name, code=code)

    def configure(self, root: Path, preset: str, toolchain: str = "", age: int = 0) -> Path:
        cache = root / "build" / preset / "CMakeCache.txt"
        cache.parent.mkdir(parents=True, exist_ok=True)
        cache.write_text(f"CMAKE_TOOLCHAIN_FILE:FILEPATH={toolchain}\n" if toolchain else "CMAKE_BUILD_TYPE:STRING=Debug\n")
        os.utime(cache, (1000 - age, 1000 - age))
        return cache.parent

    def ran(self) -> list:
        return [line.split('"')[1] for line in self.log.read_text().splitlines()] if self.log.exists() else []

    def run(self, *args: str) -> int:
        return migrate.main([str(self.content), *args], engine_root=self.engine)


@pytest.fixture(name="tree")
def game_tree(tmp_path, monkeypatch):
    monkeypatch.delenv(migrate.EXECUTABLE_VARIABLE, raising=False)
    return Tree(tmp_path)


@pytest.fixture(name="cmake")
def fake_cmake(tmp_path, monkeypatch, tree):
    """`cmake` on PATH: records its arguments and builds `BagiMigrate` of the given version into the folder."""

    def install(version: int = VERSION, code: int = 0) -> Path:
        calls = tmp_path / "cmake.log"
        program = tree.text("built", version)
        script = f"""#!{sys.executable}
import os, sys
from pathlib import Path
with open({str(calls)!r}, "a") as log:
    log.write(" ".join(sys.argv[1:]) + "\\n")
print("compiling")
if {code} == 0:
    path = Path(sys.argv[2]) / "bin" / {migrate.EXECUTABLE!r}
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text({program!r})
    path.chmod(0o755)
sys.exit({code})
"""
        write_script(tmp_path / "tools" / "cmake", script)
        monkeypatch.setenv("PATH", str(tmp_path / "tools") + os.pathsep + os.environ["PATH"])
        return calls

    return install


def test_the_newest_program_of_the_game_wins_over_a_newer_one_of_the_engine(tree):
    tree.program(tree.game, "old", age=20)
    tree.program(tree.game, "new", age=10)
    tree.program(tree.engine, "newest")

    assert tree.run() == 0
    assert tree.ran() == ["game/new"]


def test_the_engine_is_looked_at_when_the_game_has_no_build(tree):
    tree.program(tree.engine, "debug")

    assert tree.run() == 0
    assert tree.ran() == ["engine/debug"]


def test_a_folder_above_that_is_no_game_is_not_looked_at(tree, capfd):
    tree.program(tree.game, "debug")
    (tree.game / "CMakeLists.txt").unlink()

    assert tree.run() == 2
    assert "no configured build folder" in capfd.readouterr().err


def test_a_named_program_comes_from_the_argument_then_the_environment(tree, monkeypatch):
    tree.program(tree.game, "debug")
    named = write_script(tree.content.parent / "named", tree.text("named"))
    other = write_script(tree.content.parent / "other", tree.text("other"))
    monkeypatch.setenv(migrate.EXECUTABLE_VARIABLE, str(other))

    assert tree.run() == 0
    assert tree.run("--exe", str(named)) == 0
    assert tree.ran() == ["other", "named"]


def test_a_named_program_is_never_built(tree, cmake, capfd):
    calls = cmake()
    stale = write_script(tree.content.parent / "stale", tree.text("stale", version=VERSION - 1))

    assert tree.run("--exe", str(stale)) == 2
    assert tree.run("--exe", str(stale.parent / "absent")) == 2
    err = capfd.readouterr().err
    assert f"does not migrate to content version {VERSION}" in err and "there is no program" in err
    assert not calls.exists() and tree.ran() == []


def test_a_program_of_another_content_version_is_built_again(tree, cmake, capfd):
    calls = cmake()
    folder = tree.configure(tree.game, "debug")
    tree.program(tree.game, "debug", version=VERSION - 1)

    assert tree.run() == 0
    assert calls.read_text() == f"--build {folder} --target BagiMigrate\n"
    assert tree.ran() == ["built"]
    captured = capfd.readouterr()
    assert "building BagiMigrate" in captured.err and "compiling" not in captured.out


def test_the_newest_native_configured_folder_is_built_when_there_is_no_program(tree, cmake):
    calls = cmake()
    tree.configure(tree.game, "older", age=20)
    folder = tree.configure(tree.game, "native", age=10)
    tree.configure(tree.game, "web", toolchain="/e/cmake/toolchains/emscripten.cmake")
    tree.configure(tree.game, "android", toolchain="/e/cmake/android/BagiAndroidToolchain.cmake")

    assert tree.run() == 0
    assert calls.read_text() == f"--build {folder} --target BagiMigrate\n"


@pytest.mark.parametrize("version, code, message", [(VERSION, 1, "the build failed"), (VERSION - 1, 0, "gave no BagiMigrate")])
def test_a_build_that_gives_no_current_program_exits_2(tree, cmake, capfd, version, code, message):
    cmake(version=version, code=code)
    tree.configure(tree.game, "debug")

    assert tree.run() == 2
    assert message in capfd.readouterr().err
    assert tree.ran() == []


def test_without_a_build_folder_it_names_the_two_commands(tree, capfd):
    tree.configure(tree.game, "web", toolchain="/e/emscripten.cmake")

    assert tree.run() == 2
    err = capfd.readouterr().err
    assert "cmake --preset " in err and "--target BagiMigrate" in err and str(tree.game) in err


def test_the_arguments_and_the_exit_code_pass_through(tree):
    program = tree.program(tree.game, "debug", code=1)

    assert tree.run("--check", "--backup", "copies", "--content-version", "5") == 1
    assert migrate.main(["--root", str(tree.content), "--exe", str(program)], engine_root=tree.engine) == 1
    first, second = tree.log.read_text().splitlines()
    backup = str(Path("copies").resolve())
    assert first == f'["game/debug", ["{tree.content}", "--check", "--backup", "{backup}", "--content-version", "5"]]'
    assert second == f'["game/debug", ["{tree.content}"]]'


def test_diff_compares_what_the_program_wrote_aside_and_leaves_the_sources(tree, capfd):
    tree.program(tree.game, "debug")
    source = tree.content / "config" / "A.xml"
    source.parent.mkdir()
    source.write_text('<node contentVersion="4"/>')

    assert tree.run("--diff") == 0

    out = capfd.readouterr().out.splitlines()
    assert out == ["config/A.xml: 4 to 5 (step): 1 element", "--- a/config/A.xml", "+++ b/config/A.xml", "@@ -1 +1 @@",
                   '-<node contentVersion="4"/>', "\\ No newline at end of file", '+<node contentVersion="5"/>',
                   "migrate: 1 content file: done"]
    assert source.read_text() == '<node contentVersion="4"/>'


def test_diff_shows_a_file_under_a_new_name_as_new(tree, capfd):
    tree.program(tree.game, "debug")

    assert tree.run("--diff") == 0

    out = capfd.readouterr().out.splitlines()
    assert out[1:] == ["--- /dev/null", "+++ b/config/A.xml", "@@ -0,0 +1 @@", '+<node contentVersion="5"/>', "migrate: 1 content file: done"]


def test_steps_are_refused_with_where_a_step_goes(tree, capfd):
    tree.program(tree.game, "debug")

    assert tree.run("--steps", "tools/steps") == 2
    assert "MigrationStepRegistrar" in capfd.readouterr().err
    assert tree.ran() == []
