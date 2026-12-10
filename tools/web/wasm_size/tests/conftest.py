"""The fixtures that the tests of more than one module of tools/web/wasm_size share."""

import sys
from pathlib import Path

import pytest

# The modules of the folder above are imported by their plain names
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

FAKE_DEMANGLER = """\
import sys
log = {log!r}
data = sys.stdin.read()
with open(log, "a", encoding="utf-8") as out:
    out.write("RUN\\n" + data)
{body}
"""

# Demangles by wrapping: `_Z3foov` -> `demangled(_Z3foov)`, anything else as it came
WRAP = """\
for line in data.split("\\n")[:-1]:
    print("demangled(" + line + ")" if line.startswith("_Z") else line)
"""
# Drops the last line of the answer
SHORT = """\
for line in data.split("\\n")[:-2]:
    print(line)
"""


def make_demangler(folder, body: str):
    """An executable that runs the Python of the test (a script with a shebang, a .bat on Windows); it appends what it was given to
    `calls.txt` of `folder`, one `RUN` line per process."""
    log = folder / "calls.txt"
    script = folder / "fake_cxxfilt.py"
    script.write_text(FAKE_DEMANGLER.format(log=str(log), body=body), encoding="utf-8")
    if sys.platform == "win32":
        exe = folder / "fake-cxxfilt.bat"
        exe.write_text(f'@"{sys.executable}" "{script}" %*\r\n@exit /b %ERRORLEVEL%\r\n')
        return exe
    exe = folder / "fake-cxxfilt"
    exe.write_text(f"#!{sys.executable}\nimport runpy\nrunpy.run_path({str(script)!r}, run_name='__main__')\n")
    exe.chmod(0o755)
    return exe


@pytest.fixture
def fake_demangler(tmp_path):
    return make_demangler(tmp_path, WRAP)


@pytest.fixture
def short_demangler(tmp_path):
    return make_demangler(tmp_path, SHORT)
