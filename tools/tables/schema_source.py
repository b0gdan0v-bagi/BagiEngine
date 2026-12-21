"""Where `import` gets the schema of the app from: a JSON file, or the built app itself, asked over its control API.

A designer without a schema file gives the executable (`--exe`, or `--preset` with `--app`); the app is started headless, asked for `schema` by
`tools/schema/export_schema.py` and quit. Every failure here is a `SchemaError` that says what to do: a tool that writes configs never skips.
"""

import json
from pathlib import Path

import tables_common  # noqa: F401  (puts tools/schema, and through it tools/control, on sys.path)
from export_schema import ExportError, export_schema
from app_process import DEFAULT_STARTUP_TIMEOUT, preset_executable
from schema_model import Schema, SchemaError

from bagi_control_client import UNKNOWN_METHOD, ControlError


def load_schema_file(path: Path) -> Schema:
    try:
        return Schema(json.loads(path.read_text(encoding="utf-8")))
    except OSError as error:
        raise SchemaError(f"cannot read the schema {path}: {error.strerror or error}") from error
    except ValueError as error:
        raise SchemaError(f"the schema {path} is not JSON: {error}") from error


def schema_from_app(exe: Path, startup_timeout: float = DEFAULT_STARTUP_TIMEOUT) -> Schema:
    if not exe.is_file():
        raise SchemaError(f"the app {exe} does not exist, build it first")
    try:
        return Schema(export_schema(exe.resolve(), startup_timeout))
    except ExportError as error:
        hint = ""
        if isinstance(error.__cause__, ControlError) and error.__cause__.code == UNKNOWN_METHOD:
            hint = "\nthe app is built from an engine without the control method `schema`: update the engine and build the app again"
        raise SchemaError(f"cannot get the schema from the app {exe}: {error}{hint}") from error


def schema_from_preset(preset: str, app: str, root: Path | None, startup_timeout: float = DEFAULT_STARTUP_TIMEOUT) -> Schema:
    exe = preset_executable(preset, app, root)
    if not exe.is_file():
        raise SchemaError(f"the app {exe} is not built, build it first (cmake --build --preset {preset} --target {app})")
    return schema_from_app(exe, startup_timeout)
