"""check_removed_names.py on small trees made in a temp folder."""

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_removed_names as removed  # noqa: E402

# A row of its own, so that the cases of the allow list do not depend on the rows of the engine.
ROW = removed.names("IGame", "IApp", {"old/": "a fixture that keeps the old name"})


def write(root: Path, relative: str, text: str) -> str:
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    return relative


def found(root: Path, files: list[str], rows=removed.ROWS) -> list[str]:
    """The findings without the stale allow rows, which a tree this small always has."""
    return [line for line in removed.check(root, files, rows) if "stale allow row" not in line]


@pytest.mark.parametrize(
    "text",
    [
        "class Demo: public IGame {};",
        "session.call('list_games')",
        'root("game")',
        '{"root": "game", "method": "Reload"}',
        "be_add_game_executable(Demo)",
        "be_add_app_executable(Demo GAME_ROOT here)",
        "-DBAGI_GAME_ROOT=x",
        "Demo --game --headless",
        "python3 export.py --test-games",
        "MemTag::Game",
        '<context game="Demo"/>',
        "GameManager::GetInstance()",
        "#include <Games/AppManager.h>",
        "LINK GamesModule",
        "add_subdirectory(x/src/Modules/Games)",
        "`Games/CLAUDE.md`",
        "tools/web/web_game.py",
        "test_web_game.py",
        "games-replay.md",
    ],
)
def test_a_name_that_came_back_is_found(tmp_path, text):
    files = [write(tmp_path, "src/Foo.cpp", f"first line\n{text}\n")]
    problems = found(tmp_path, files)
    assert problems and all(line.startswith("src/Foo.cpp:2: ") and "was removed, use" in line for line in problems)


@pytest.mark.parametrize(
    "text",
    [
        "#include <GameManager/CoreManager.h>",
        "src/Modules/BECore/GameManager/",
        "class Card: public ISeatedGame {};",
        "AdvanceGameTime();",
        'blender_publish.app_root("game")',
        'settings["gameRoots"]',
        "bagi_game",
        "--gamepad",
        "a game mechanic",
        "D:/Games/Chess",
        "/Users/dev/Documents/My Games/w1",
        "~/Games/data.bin",
        "check gameweb/config",
    ],
)
def test_a_name_that_stays_is_no_finding(tmp_path, text):
    files = [write(tmp_path, "src/Foo.cpp", text)]
    assert found(tmp_path, files) == []


@pytest.mark.parametrize("path", ["config/GameWidgetsConfig.xml", "src/Modules/Games/CMakeLists.txt"])
def test_a_file_named_as_a_removed_one_is_found_by_its_path(tmp_path, path):
    files = [write(tmp_path, path, "")]
    assert [line.split(": ")[0] for line in found(tmp_path, files)] == [f"{path}:0"]


def test_an_allowed_path_keeps_the_old_name(tmp_path):
    files = [write(tmp_path, "old/Foo.cpp", "IGame")]
    assert removed.check(tmp_path, files, (ROW,)) == []


def test_an_allowed_path_without_a_hit_is_found(tmp_path):
    files = [write(tmp_path, "old/Foo.cpp", "IApp")]
    problems = removed.check(tmp_path, files, (ROW,))
    assert len(problems) == 1 and problems[0].startswith("old/: stale allow row")


@pytest.mark.parametrize("path", ["changelog/x.md", "src/Modules/BECore/Migrate/Steps/S.cpp", "tools/migrate/a.xml", "tests/BECore/MigrationRunTest.cpp", "external/x.h"])
def test_history_and_migration_keep_the_old_names(tmp_path, path):
    files = [write(tmp_path, path, "IGame")]
    assert found(tmp_path, files) == []


def test_main_scans_the_tracked_files(tmp_path, capsys):
    write(tmp_path, "src/Tracked.cpp", "IControllableGame")
    write(tmp_path, "src/Untracked.cpp", "IControllableGame")
    subprocess.run(["git", "-C", str(tmp_path), "init", "-q"], check=True)
    subprocess.run(["git", "-C", str(tmp_path), "add", "src/Tracked.cpp"], check=True)
    assert removed.main(["--root", str(tmp_path)]) == removed.EXIT_FINDINGS
    output = capsys.readouterr().out
    assert "src/Tracked.cpp:1: `IControllableGame` was removed, use `IControllableApp`" in output
    assert "Untracked" not in output


def test_main_refuses_a_folder_git_cannot_list(tmp_path):
    assert removed.main(["--root", str(tmp_path / "missing")]) == removed.EXIT_ERROR


def test_the_table_has_a_row_per_name_and_what_an_app_must_know(capsys):
    assert removed.main(["--table"]) == removed.EXIT_OK
    lines = capsys.readouterr().out.splitlines()
    assert lines[:2] == ["| old | new |", "|-----|-----|"]
    assert "| `IGame` | `IApp` |" in lines
    assert sum(line.startswith("| ") for line in lines) == len(removed.ROWS) + 1
    assert any("tools/migrate/migrate.py" in line for line in lines)
