"""A fake program for a tool that starts an executable by its path or by its name on PATH: Python source made into one file the system runs itself."""

import importlib.util
import io
import platform
import sys
import zipfile
from pathlib import Path

import pytest


def _windows_launcher() -> bytes:
    """The stub pip makes console scripts with: it runs the interpreter of the shebang line behind it on the zip at its end. Every CPython carries it."""
    package = importlib.util.find_spec("ensurepip")
    wheels = sorted(Path(package.origin).parent.glob("_bundled/pip-*.whl")) if package else []
    name = "pip/_vendor/distlib/" + ("t64-arm.exe" if platform.machine() == "ARM64" else "t64.exe")
    for wheel in wheels:
        with zipfile.ZipFile(wheel) as archive:
            if name in archive.namelist():
                return archive.read(name)
    pytest.skip("this Python has no pip wheel to take the launcher of an .exe from")


def write_executable(path: Path, source: str) -> Path:
    """`path` as a program that runs `source`: a script with a shebang, on Windows `<path>.exe` (CreateProcess starts no script). Returns the file."""
    path.parent.mkdir(parents=True, exist_ok=True)
    if sys.platform != "win32":
        path.write_text(f"#!{sys.executable}\n{source}", encoding="utf-8")
        path.chmod(0o755)
        return path
    program = io.BytesIO()
    with zipfile.ZipFile(program, "w") as archive:
        archive.writestr("__main__.py", source)
    path = path.with_name(path.name + ".exe")
    path.write_bytes(_windows_launcher() + f'#!"{sys.executable}"\n'.encode() + program.getvalue())
    return path


def run_script(script: Path) -> str:
    """The source of a program that is `script`."""
    return f"import runpy\nrunpy.run_path({str(script)!r}, run_name='__main__')\n"
