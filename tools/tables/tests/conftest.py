"""What the tests of tools/tables share: the import root of the tool, the fixtures folder and the schema fixture."""

import json
import shutil
import sys
from pathlib import Path

import pytest

TESTS_DIR = Path(__file__).resolve().parent
TOOL_DIR = TESTS_DIR.parent
FIXTURES = TESTS_DIR / "fixtures"

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

from schema_model import Schema  # noqa: E402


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

    def write_manifest(self, data: dict) -> None:
        self.manifest.write_text(json.dumps(data), encoding="utf-8")

    def import_args(self) -> list[str]:
        return ["import", "--manifest", str(self.manifest), "--schema", str(self.schema), "--csv-dir", str(self.csv_dir), "--out-dir", str(self.out_dir)]

    def check_args(self) -> list[str]:
        return ["check", "--manifest", str(self.manifest), "--out-dir", str(self.out_dir)]
