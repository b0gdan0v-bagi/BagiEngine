"""The sidecar's settings file, tools/agentchat/local.json (git-ignored; tools/agentchat/CLAUDE.md, "Settings")."""

import json
from pathlib import Path

LOCAL_SETTINGS = Path(__file__).resolve().parent / "local.json"
BACKEND_KEY = "backend"
DEFAULT_BACKEND = "fake"
BACKENDS = ("fake",)


class SettingsError(Exception):
    """The file is there and cannot be used; the message names it."""


def load_backend(path: Path | None = None, log=print) -> str:
    """The `backend` the file names. No file means the fake, said in a log line (the sidecar still starts); a file that does not
    parse, is not an object or names an unknown backend is a SettingsError, never a silent fallback."""
    path = LOCAL_SETTINGS if path is None else path
    if not path.is_file():
        log(f"no {path.name} ({path}): using the {DEFAULT_BACKEND} backend")
        return DEFAULT_BACKEND
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SettingsError(f"{path}: cannot be read: {error}") from error
    if not isinstance(data, dict):
        raise SettingsError(f"{path}: must hold a JSON object")
    backend = data.get(BACKEND_KEY, DEFAULT_BACKEND)
    if backend not in BACKENDS:
        raise SettingsError(f"{path}: '{BACKEND_KEY}' is {backend!r}, expected one of {', '.join(BACKENDS)}")
    return backend
