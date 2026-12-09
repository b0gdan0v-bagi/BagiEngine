"""What the tests of tools/tables share: the import root of the tool, the fixtures folder and the schema fixture."""

import json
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
