"""The start of the generation service at the Windows logon, over a registry that is a dict, and the log of a service without a
console."""

import sys
from pathlib import Path

import pytest

import artgen_server
import artgen_server_autostart as autostart


class Registry:
    def __init__(self):
        self.values = {}

    def read(self, name):
        return self.values.get(name)

    def write(self, name, value):
        self.values[name] = value

    def delete(self, name):
        del self.values[name]


@pytest.fixture
def registry(monkeypatch):
    fake = Registry()
    monkeypatch.setattr(autostart, "run_key", lambda: fake)
    return fake


@pytest.fixture
def python(tmp_path, monkeypatch):
    folder = tmp_path / "Program Files"
    folder.mkdir()
    (folder / "pythonw.exe").write_bytes(b"")
    monkeypatch.setattr(sys, "executable", str(folder / "python.exe"))
    # A temporary folder of macOS alone is longer than what Windows takes
    monkeypatch.setattr(autostart, "MAX_COMMAND", 2000)
    return folder / "pythonw.exe"


def test_install_status_and_remove(registry, python, tmp_path, monkeypatch, capsys):
    monkeypatch.chdir(tmp_path)
    assert artgen_server.main(["autostart", "status"]) == 0
    assert "not installed" in capsys.readouterr().out

    assert artgen_server.main(["autostart", "install", "--data", "my data", "--port", "9000", "--origin", "https://a.example",
                               "--origin", "https://b.example"]) == 0
    script = Path(artgen_server.__file__).resolve()
    command = registry.values[autostart.VALUE_NAME]
    # The logon runs from another folder, so the data folder is written out in full
    assert command == " ".join(f'"{part}"' for part in (
        python, script, "serve", "--data", Path.cwd() / "my data", "--port", "9000", "--origin", "https://a.example",
        "--origin", "https://b.example"))

    capsys.readouterr()
    assert artgen_server.main(["autostart", "status"]) == 0
    assert command in capsys.readouterr().out

    assert artgen_server.main(["autostart", "remove"]) == 0
    assert registry.values == {}
    assert artgen_server.main(["autostart", "remove"]) == 0
    assert "was not installed" in capsys.readouterr().out


def test_a_quote_and_a_trailing_backslash_stay_inside_their_argument(registry, python):
    command = autostart.command_line("s.py", ["--url", 'a"b', "--data", "D:\\"])
    assert command.endswith(r'"--url" "a\"b" "--data" "D:\\"')


def test_a_command_windows_would_not_take_is_refused(registry, python, monkeypatch, capsys):
    monkeypatch.setattr(autostart, "MAX_COMMAND", 40)
    assert artgen_server.main(["autostart", "install"]) == 1
    assert registry.values == {}
    assert "shorter paths" in capsys.readouterr().err


def test_a_python_without_pythonw_is_refused(registry, python, capsys):
    python.unlink()
    assert artgen_server.main(["autostart", "install"]) == 1
    assert registry.values == {}
    assert "pythonw.exe" in capsys.readouterr().err


@pytest.mark.skipif(sys.platform == "win32", reason="the refusal of another system")
def test_another_system_gets_a_sentence(capsys):
    for action in ("install", "remove", "status"):
        assert artgen_server.main(["autostart", action]) == 1
        assert "Windows only" in capsys.readouterr().err


def test_without_a_console_serve_writes_into_the_log(tmp_path, monkeypatch):
    data = tmp_path / "data"
    monkeypatch.setattr(sys, "stdout", None)
    monkeypatch.setattr(sys, "stderr", None)

    def serve(_args):
        print("warning: something", file=sys.stderr)
        return 0

    monkeypatch.setattr(artgen_server, "serve", serve)
    assert artgen_server.main(["serve", "--data", str(data)]) == 0
    sys.stdout.close()
    assert (data / autostart.LOG_NAME).read_text(encoding="utf-8") == "warning: something\n"


def test_a_log_past_its_limit_starts_anew(tmp_path, monkeypatch):
    monkeypatch.setattr(autostart, "MAX_LOG_BYTES", 8)
    monkeypatch.setattr(sys, "stdout", sys.stdout)
    monkeypatch.setattr(sys, "stderr", sys.stderr)
    (tmp_path / autostart.LOG_NAME).write_text("an older run of the service\n", encoding="utf-8")
    autostart.log_to_file(tmp_path)
    print("new")
    sys.stdout.close()
    assert (tmp_path / autostart.LOG_NAME).read_text(encoding="utf-8") == "new\n"
