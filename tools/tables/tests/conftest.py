"""What the tests of tools/tables share: the import root of the tool, the fixtures folder and the schema fixture."""

import json
import shutil
import sys
from collections.abc import Callable, Iterator
from pathlib import Path

import pytest

TESTS_DIR = Path(__file__).resolve().parent
TOOL_DIR = TESTS_DIR.parent
FIXTURES = TESTS_DIR / "fixtures"

for folder in (TOOL_DIR, TOOL_DIR.parent / "control" / "tests"):  # the second one holds `fake_executable`, which makes the fake game a program
    if str(folder) not in sys.path:
        sys.path.insert(0, str(folder))

from schema_model import Schema  # noqa: E402
from sheet_server import SheetServer  # noqa: E402
from tables import main  # noqa: E402


@pytest.fixture
def sheet_server() -> Iterator[SheetServer]:
    server = SheetServer()
    server.start()
    yield server
    server.stop()


@pytest.fixture
def schema_data() -> dict:
    return json.loads((FIXTURES / "schema.json").read_text(encoding="utf-8"))


@pytest.fixture
def schema(schema_data: dict) -> Schema:
    return Schema(schema_data)


@pytest.fixture
def workspace(tmp_path: Path) -> "Workspace":
    """A copy of the fixture inputs in a temp folder that a test may change: the manifest, the schema, the CSV folder and an empty out folder."""
    return Workspace(tmp_path)


@pytest.fixture
def roster(tmp_path: Path) -> "Workspace":
    """The same, for the roster set: references, child tables, a map of objects, a map cell and a pair."""
    return Workspace(tmp_path, FIXTURES / "roster")


class Workspace:
    def __init__(self, root: Path, source: Path = FIXTURES) -> None:
        self.manifest = root / "tables.json"
        self.schema = root / "schema.json"
        self.csv_dir = root / "csv"
        self.out_dir = root / "out"
        self.exported_dir = root / "exported"  # where `export` writes the sheets, so the designer's `csv_dir` stays as it is
        self.fetched_dir = root / "fetched"  # where `fetch` writes; `csv_dir` holds the sheets the test server serves
        shutil.copy(source / "manifest.json", self.manifest)
        shutil.copy(FIXTURES / "schema.json", self.schema)
        shutil.copytree(source / "csv", self.csv_dir)

    @property
    def heroes_xml(self) -> Path:
        return self.out_dir / "Heroes.xml"

    @property
    def roster_xml(self) -> Path:
        return self.out_dir / "Roster.xml"

    def write_sheet(self, name: str, text: str) -> None:
        (self.csv_dir / f"{name}.csv").write_text(text, encoding="utf-8", newline="")

    def edit_sheet(self, name: str, old: str, new: str) -> None:
        """Replaces `old` in the sheet's file; `old` must be there, so a changed fixture fails the test that edits it."""
        path = self.csv_dir / f"{name}.csv"
        text = path.read_text(encoding="utf-8")
        assert old in text, f"{old!r} is not in {name}.csv"
        path.write_text(text.replace(old, new, 1), encoding="utf-8", newline="")

    def append_rows(self, name: str, rows: str) -> None:
        path = self.csv_dir / f"{name}.csv"
        path.write_text(path.read_text(encoding="utf-8") + rows, encoding="utf-8", newline="")

    def edit_schema(self, change: Callable[[dict[str, dict]], None]) -> None:
        """Applies `change` to the types of the schema by name."""
        data = json.loads(self.schema.read_text(encoding="utf-8"))
        change({entry["name"]: entry for entry in data["types"]})
        self.schema.write_text(json.dumps(data), encoding="utf-8")

    def edit_manifest(self, change: Callable[[dict], None]) -> None:
        data = json.loads(self.manifest.read_text(encoding="utf-8"))
        change(data)
        self.write_manifest(data)

    def write_manifest(self, data: dict) -> None:
        self.manifest.write_text(json.dumps(data), encoding="utf-8")

    def import_args(self) -> list[str]:
        return ["import", "--manifest", str(self.manifest), "--schema", str(self.schema), "--csv-dir", str(self.csv_dir), "--out-dir", str(self.out_dir)]

    def export_args(self, *extra: str) -> list[str]:
        return ["export", "--manifest", str(self.manifest), "--schema", str(self.schema), "--out-dir", str(self.out_dir), "--csv-dir", str(self.exported_dir), *extra]

    def fetch_args(self, base_url: str, *extra: str) -> list[str]:
        return ["fetch", "--manifest", str(self.manifest), "--csv-dir", str(self.fetched_dir), "--base-url", base_url, *extra]

    def check_args(self) -> list[str]:
        return ["check", "--manifest", str(self.manifest), "--out-dir", str(self.out_dir)]

    def stale_check_args(self) -> list[str]:
        """`check` that also compares the configs with what the sheets give now."""
        return [*self.check_args(), "--csv-dir", str(self.csv_dir), "--schema", str(self.schema)]


def run_import(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> tuple[int, list[str]]:
    """The exit code of `import` and the lines it printed to stderr."""
    code = main(workspace.import_args())
    return code, capsys.readouterr().err.splitlines()
