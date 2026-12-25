import ctypes
import json
import os
import shutil
import sys
import time
from pathlib import Path

import pytest

TESTS_DIR = Path(__file__).resolve().parent
ARENA_DIR = TESTS_DIR.parent
INVENTED_DIR = TESTS_DIR / "invented"

sys.path.insert(0, str(ARENA_DIR))

import arena_host  # noqa: E402
import arena_project  # noqa: E402
import arena_run  # noqa: E402
import arena_tasks  # noqa: E402


class InventedGame:
    """A checkout of the invented game in a temp folder, laid out as a game's: rules file, adapter, program and data."""

    def __init__(self, root: Path):
        self.root = root
        self.block = {"app": "invented", "adapter": "lab/adapter.py", "tasks": "lab/tasks",
                      "runTool": ["{python}", "{engine}/tools/arena/arena.py", "--root", "{root}"]}
        for source, target in (("adapter.py", "lab/adapter.py"), ("program.py", "build/program.py"), ("base.json", "data/base.json")):
            path = root / target
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(INVENTED_DIR / source, path)
        (root / "lab" / "tasks").mkdir()
        self.write_rules()

    @property
    def adapter_file(self) -> Path:
        return self.root / "lab" / "adapter.py"

    def write_rules(self, text: str | None = None) -> None:
        """The rules file with `self.block`, or with `text` as it is."""
        if text is None:
            text = f"# The arena\n\n## Arena\n\n```json\n{json.dumps(self.block, indent=2)}\n```\n"
        path = self.root / arena_project.RULES_FILE
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")

    def extend_adapter(self, code: str) -> None:
        """Appends `code` to the adapter module, to change one member of its class for one test."""
        with self.adapter_file.open("a", encoding="utf-8", newline="\n") as file:
            file.write(f"\n\n{code}\n")

    def write_task(self, name: str, task) -> None:
        """The task file `name` with `task` as JSON, or as it is when it is a string."""
        text = task if isinstance(task, str) else json.dumps(task, indent=2, ensure_ascii=False)
        (self.root / "lab" / "tasks" / f"{name}.json").write_text(text, encoding="utf-8", newline="\n")

    def catalog(self) -> arena_tasks.Catalog:
        return arena_tasks.open_catalog(arena_project.load_project(self.root))

    def new_run(self, task: dict, name: str = "task", scale: float = 1.0) -> Path:
        """Writes the task and makes a run of it."""
        self.write_task(name, task)
        return arena_run.create(self.catalog(), name, scale)


def compare_task(**changes) -> dict:
    """A task of the kind `compare` that can start, with the keys of `changes` over its own; None removes a key."""
    task = {"title": "Two of the invented game", "kind": "compare", "profile": "base", "players": ["a", "b"],
            "ranges": [{"name": "main", "first": 1000, "seeds": 100, "others": "calm", "judged": True},
                       {"name": "side", "first": 5000, "seeds": 40}],
            "verdict": {"player": "b", "metric": "tally", "above": ["main"]}}
    task.update(changes)
    return {key: value for key, value in task.items() if value is not None}


def one_range(first: int, seeds: int, judged: bool = False, name: str = "only") -> dict:
    """A task with a single range and no verdict."""
    return compare_task(ranges=[{"name": name, "first": first, "seeds": seeds, "judged": judged}], verdict=None)


def finals_task(**changes) -> dict:
    """A task of the invented game's own kind `finals`, of 4 portions in the first range and 2 in the second."""
    task = {"title": "The finals of the invented game", "kind": "finals", "profile": "base", "portionCells": 30,
            "crew": ["a", "b", "c"], "ranges": [{"name": "heats", "first": 1000, "seeds": 40, "judged": True},
                                                {"name": "final", "first": 2000, "seeds": 30, "judged": True}]}
    task.update(changes)
    return {key: value for key, value in task.items() if value is not None}


def sweep_task(**changes) -> dict:
    """A task of the engine's kind `sweep`, for an adapter with `sweeps`: 4 cases of a grid, two participants, `a` the
    reference."""
    task = {"title": "Steps of the invented game", "kind": "sweep", "profile": "base", "players": ["a", "b"], "reference": "a",
            "grid": {"step": [0.5, 0.25], "size": {"from": 16, "to": 64, "count": 2}}}
    task.update(changes)
    return {key: value for key, value in task.items() if value is not None}


# Whatever a test waits for happens at once or not at all; the limit is for a loaded PC.
WAIT_SECONDS = 60


def task_file(tmp_path, task, name: str = "from-entry") -> Path:
    """A task file in a folder that is no part of the game's checkout."""
    path = tmp_path / "elsewhere" / f"{name}.json"
    path.parent.mkdir(exist_ok=True)
    path.write_text(task if isinstance(task, str) else json.dumps(task), encoding="utf-8")
    return path


def wait_until(condition, what: str, seconds: float = WAIT_SECONDS):
    """The first true value of `condition`, which is asked again and again; fails the test after `seconds`."""
    deadline = time.monotonic() + seconds
    while True:
        value = condition()
        if value:
            return value
        assert time.monotonic() < deadline, f"waited {seconds} s for {what}"
        time.sleep(0.05)


def process_alive(pid: int) -> bool:
    if os.name != "nt":
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return False
        return True
    # `os.kill(pid, 0)` is a Ctrl+C there
    synchronize, still_running = 0x00100000, 0x00000102
    kernel32 = ctypes.WinDLL("kernel32")
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel32.OpenProcess(synchronize, False, pid)
    if not handle:
        return False
    try:
        return kernel32.WaitForSingleObject(handle, 0) == still_running
    finally:
        kernel32.CloseHandle(handle)


def journal_of(folder: Path) -> list[dict]:
    """The lines of a run's journal."""
    return [json.loads(line) for line in (folder / "journal.jsonl").read_bytes().splitlines()]


def results_of(folder: Path) -> tuple:
    """What a run has found: the portions with their cells in the order they were played, and the report's bytes."""
    return [(line["key"], line["portion"], line["cells"]) for line in journal_of(folder)], (folder / "report.md").read_bytes()


@pytest.fixture(autouse=True)
def isolation(tmp_path, monkeypatch):
    """No test reaches the runs of this PC, and what loading an adapter adds to the interpreter is taken back."""
    monkeypatch.setenv(arena_project.HOME_ENV, str(tmp_path / "home"))
    monkeypatch.setattr(arena_run, "ENGINE_DIR", tmp_path / "no-engine")  # the state of the real checkout is not the test's
    monkeypatch.setattr(sys, "path", list(sys.path))
    yield
    for name, module in list(sys.modules.items()):
        file = getattr(module, "__file__", None)
        if file and Path(file).is_relative_to(tmp_path):
            del sys.modules[name]


@pytest.fixture
def played(monkeypatch) -> list:
    """The first seed and the seeds of every portion the runner starts the program for, in this process."""
    started = []
    real = arena_host.run_portion

    def counted(argv, cwd, stop_requested):
        started.append((int(argv[argv.index("--first") + 1]), int(argv[argv.index("--seeds") + 1])))
        return real(argv, cwd, stop_requested)

    monkeypatch.setattr(arena_host, "run_portion", counted)
    return started


@pytest.fixture
def game(tmp_path) -> InventedGame:
    return InventedGame(tmp_path / "game")


@pytest.fixture
def sweeping(game) -> InventedGame:
    """The game with the engine's kind `sweep` turned on."""
    game.extend_adapter("Arena.sweeps = True")
    return game
