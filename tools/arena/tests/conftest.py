import json
import shutil
import sys
from pathlib import Path

import pytest

TESTS_DIR = Path(__file__).resolve().parent
ARENA_DIR = TESTS_DIR.parent
INVENTED_DIR = TESTS_DIR / "invented"

sys.path.insert(0, str(ARENA_DIR))

import arena_project  # noqa: E402


class InventedGame:
    """A checkout of the invented game in a temp folder, laid out as a game's: rules file, adapter, program and data."""

    def __init__(self, root: Path):
        self.root = root
        self.block = {"game": "invented", "adapter": "lab/adapter.py", "tasks": "lab/tasks",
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


@pytest.fixture(autouse=True)
def isolation(tmp_path, monkeypatch):
    """No test reaches the runs of this PC, and what loading an adapter adds to the interpreter is taken back."""
    monkeypatch.setenv(arena_project.HOME_ENV, str(tmp_path / "home"))
    monkeypatch.setattr(sys, "path", list(sys.path))
    yield
    for name, module in list(sys.modules.items()):
        file = getattr(module, "__file__", None)
        if file and Path(file).is_relative_to(tmp_path):
            del sys.modules[name]


@pytest.fixture
def game(tmp_path) -> InventedGame:
    return InventedGame(tmp_path / "game")
