"""How the engine's Python tools read one setting of a `.env` file (`tools/common/CLAUDE.md`, "Settings"). Standard library only."""

from __future__ import annotations

import re
from pathlib import Path
from typing import Mapping

ENV_FILE = ".env"


class EnvError(Exception):
    """The file cannot be read, or the line of the asked name is malformed. The message never holds a value."""


def env_value(path: Path, name: str) -> str | None:
    """The value of `name` in the file (the last one when it is repeated); None when the name is absent. A line may start with
    `export `; a quoted value ends at its quote, and an unquoted one at a `#` after a space."""
    try:
        text = path.read_text(encoding="utf-8-sig")
    except UnicodeDecodeError:
        raise EnvError(f"{path} is not UTF-8 text, so {name} cannot be read from it") from None
    except OSError as error:
        raise EnvError(f"cannot read {path}: {type(error).__name__}") from None
    value = None
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if line.startswith("export "):
            line = line[len("export "):].lstrip()
        key, separator, raw = line.partition("=")
        if not separator or key.strip() != name:
            continue
        raw = raw.strip()
        if raw[:1] in ("'", '"'):
            closing = raw.find(raw[0], 1)
            rest = raw[closing + 1:].strip() if closing > 0 else "-"
            if closing < 0 or (rest and not rest.startswith("#")):
                raise EnvError(f"line {number} of {path} is malformed: the quote of {name} does not close cleanly")
            value = raw[1:closing]
        else:
            value = re.split(r"\s#", raw, maxsplit=1)[0].strip()
    return value


def setting(name: str, environ: Mapping[str, str], env_dir: Path) -> str | None:
    """`name` of the environment, else of `<env_dir>/.env`; None when neither holds a value."""
    if environ.get(name):
        return environ[name]
    env_file = Path(env_dir) / ENV_FILE
    if not env_file.is_file():
        return None
    return env_value(env_file, name) or None
