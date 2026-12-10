"""The fixtures that the tests of more than one module of tools/web/wasm_size share."""

import sys
from pathlib import Path

import pytest
import wasm_fixtures as fx

# The modules of the folder above are imported by their plain names
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import wasm_names  # noqa: E402
import wasm_size  # noqa: E402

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


NAMES = {"_ZA": "ns::Foo::run(int)", "_ZB": "ns::Foo::stop()", "_ZC": "ns::bar()", "_ZD": "memcpy"}
TABLE_DEMANGLER = f"""\
table = {NAMES!r}
for line in data.split("\\n")[:-1]:
    print(table.get(line, line))
"""
BODIES = tuple(b"\x00" * (3 * (i + 1)) + b"\x0b" for i in range(4))


def write_game(folder, symbols="0:_ZA\n1:_ZB\n2:_ZC\n3:_ZD\n", name_section=None, bodies=BODIES, name="Game"):
    """`<name>.wasm` of four functions (`bodies`) and, when `symbols` is not None, `<name>.html.symbols` beside it."""
    customs = (fx.name_section(name_section),) if name_section else ()
    wasm = folder / f"{name}.wasm"
    wasm.write_bytes(fx.module(bodies=bodies, data=(fx.active_segment(b"hello"),), customs_after=customs))
    if symbols is not None:
        (folder / f"{name}.html.symbols").write_text(symbols, encoding="utf-8")
    return wasm


@pytest.fixture
def table_demangler(tmp_path_factory, monkeypatch):
    exe = make_demangler(tmp_path_factory.mktemp("demangler"), TABLE_DEMANGLER)
    monkeypatch.setattr(wasm_names, "find_demangler", lambda *args, **kwargs: exe)
    return exe


def run(capsys, *args):
    """`wasm_size.main(args)` as (exit code, stdout, stderr)."""
    code = wasm_size.main(list(args))
    captured = capsys.readouterr()
    return code, captured.out, captured.err


def one_line_failure(capsys, *args):
    """Runs the command, checks that it failed with the one line `wasm_size: <reason>`, and returns that line."""
    code, out, err = run(capsys, *args)
    assert (code, out) == (1, "")
    assert err.startswith("wasm_size: ") and err.count("\n") == 1 and "Traceback" not in err
    return err
