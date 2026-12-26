"""
The start of the generation service at the person's Windows logon, and the log of one that has no console
(tools/artgen/server/CLAUDE.md, "Setup on Windows"). Standard library only.

The entry is a value of the user's `Run` key: no administrator, and the service runs as the person whose tokens, ComfyUI and Blender
it uses.
"""

import os
import re
import sys
import threading
from pathlib import Path

RUN_KEY = r"Software\Microsoft\Windows\CurrentVersion\Run"
VALUE_NAME = "BagiArtServer"
# Windows documents no longer command line for this key
MAX_COMMAND = 260
WINDOWLESS_PYTHON = "pythonw.exe"
LOG_NAME = "server.log"
MAX_LOG_BYTES = 1024 * 1024


class AutostartError(Exception):
    """A refusal, in a sentence for the person."""


class _RunKey:
    """The values of the user's `Run` key: the one place that touches the registry."""

    def read(self, name):
        import winreg

        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY) as key:
                return winreg.QueryValueEx(key, name)[0]
        except FileNotFoundError:
            return None

    def write(self, name, value):
        import winreg

        with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, RUN_KEY, 0, winreg.KEY_SET_VALUE) as key:
            winreg.SetValueEx(key, name, 0, winreg.REG_SZ, value)

    def delete(self, name):
        import winreg

        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY, 0, winreg.KEY_SET_VALUE) as key:
            winreg.DeleteValue(key, name)


def run_key():
    if os.name != "nt":
        raise AutostartError("autostart is for Windows only: on this system start 'serve' with the system's own means")
    return _RunKey()


def _quote(part):
    """`part` as one argument of a Windows command line, by the rules of the C runtime that splits it again."""
    escaped = re.sub(r'(\\*)"', r'\1\1\\"', part)
    return '"' + re.sub(r"(\\+)$", r"\1\1", escaped) + '"'


def command_line(script, flags):
    """What the logon runs: the interpreter without a window beside the one that runs now, the script and `serve` with `flags`."""
    python = Path(sys.executable).with_name(WINDOWLESS_PYTHON)
    if not python.is_file():
        raise AutostartError(f"there is no {WINDOWLESS_PYTHON} beside {sys.executable}: run install with a Python that has one")
    return " ".join(_quote(str(part)) for part in (python, script, "serve", *flags))


def install(script, flags):
    """Writes the entry, over an earlier one; answers its command line."""
    registry = run_key()
    command = command_line(script, flags)
    if len(command) > MAX_COMMAND:
        raise AutostartError(f"the command is {len(command)} characters and Windows takes {MAX_COMMAND} at logon: use shorter paths, "
                             f"or leave out --blender where it is found without it\n{command}")
    registry.write(VALUE_NAME, command)
    return command


def installed():
    """The command line of the entry, None without one."""
    return run_key().read(VALUE_NAME)


def remove():
    """False when there was no entry."""
    registry = run_key()
    if registry.read(VALUE_NAME) is None:
        return False
    registry.delete(VALUE_NAME)
    return True


class _Log:
    """A text stream into a file that is started anew once it is past `MAX_LOG_BYTES`, so a service that runs for months and
    complains on every request cannot fill the disk."""

    def __init__(self, path):
        self._file = open(path, "a", encoding="utf-8", errors="replace", buffering=1)
        self._lock = threading.Lock()

    def write(self, text):
        with self._lock:
            if os.fstat(self._file.fileno()).st_size > MAX_LOG_BYTES:
                self._file.truncate(0)
            return self._file.write(text)

    def flush(self):
        self._file.flush()

    def close(self):
        self._file.close()


def log_to_file(data):
    """Sends what would go to the console into the data folder: `pythonw` has no streams, and every warning would be lost."""
    data = Path(data)
    data.mkdir(mode=0o700, parents=True, exist_ok=True)
    sys.stdout = sys.stderr = _Log(data / LOG_NAME)
