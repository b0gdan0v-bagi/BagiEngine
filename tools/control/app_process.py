"""Starts an app executable with the control API and connects to it. Standard library only.

    from app_process import AppProcess, build_app_command, free_port, preset_executable

    exe = preset_executable("macos-debug", "BagiStress")  # build/macos-debug/bin/BagiStress, or any path of a built app
    port = free_port()
    with AppProcess(build_app_command(exe, port), cwd=exe.parent) as app:
        client = app.connect()
        ...
        client.call("quit")

The app writes its output to a temporary file; log_tail() gives the end of it for an error message.
"""

import re
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Callable, Mapping, Sequence, TypeVar

from bagi_control_client import BagiControlClient

# Both only end a hung app: beside other test runs a sound one takes far longer than on a quiet machine
DEFAULT_STARTUP_TIMEOUT = 60.0
DEFAULT_SHUTDOWN_TIMEOUT = 60.0
CONNECT_RETRY_SECONDS = 0.1
LOG_TAIL_LINES = 25
BACKEND_UNAVAILABLE_MARKER = "is not available on this machine"  # what the app logs when a backend asked for with --backend cannot start (SDL3ApplicationFabric::Create)
PORT_TAKEN_MARKER = "cannot listen on 127.0.0.1:"  # what the app logs when it cannot bind the control or the MCP port (Application::Initialize fails)
PORT_ATTEMPTS = 2
FAILED_START_GRACE_SECONDS = 5.0  # an app that is giving up still has its log to flush
# A log line is "[Warning] [12:00:00.000] text", with the level tag wrapped in an ANSI colour when the console sink colours (ConsoleSink.cpp)
ANSI_COLOR = re.compile(r"\x1b\[[0-9;]*m")
LOG_PROBLEM_PATTERN = re.compile(r"^\[(?:Warning|Error|Fatal)\]")
REPOSITORY_ROOT = Path(__file__).resolve().parents[2]  # tools/control/app_process.py
STACKS_SCRIPT = Path(__file__).resolve().parent / "process_stacks.py"
STACKS_TIMEOUT = 60.0  # the first read of a large .pdb is slow on a loaded machine
Ready = TypeVar("Ready")


class AppLaunchError(Exception):
    """The app did not start, exited early or did not bring the control API up in time; the message has the end of its log."""


def free_port() -> int:
    """A TCP port on 127.0.0.1 that nobody listens on right now."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def preset_executable(preset: str, app: str, root: Path | None = None) -> Path:
    """Where the build of `preset` puts the executable of `app`: <root>/build/<preset>/bin/<app>[.exe] (cmake/CLAUDE.md, "Output").

    A multi-config preset (Visual Studio) puts it in bin/<Config>/; then the newest one that exists is given. `root` is the
    repository whose build/ folder is meant (default: the one holding these tools). The file may not exist: the caller reports it.
    """
    name = f"{app}.exe" if sys.platform == "win32" else app
    bin_dir = (root or REPOSITORY_ROOT) / "build" / preset / "bin"
    single_config = bin_dir / name
    if single_config.is_file() or not bin_dir.is_dir():
        return single_config
    per_config = [path for path in (config / name for config in bin_dir.iterdir() if config.is_dir()) if path.is_file()]
    return max(per_config, key=lambda path: path.stat().st_mtime) if per_config else single_config


def log_tail(log_path: Path, lines: int = LOG_TAIL_LINES) -> str:
    try:
        text = log_path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return "(no log)"
    return "\n".join(text[-lines:])


def log_problems(log_path: Path) -> list[str]:
    """The lines of the app's log whose level is Warning, Error or Fatal (the colour codes are removed)."""
    try:
        lines = log_path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return []
    plain = (ANSI_COLOR.sub("", line) for line in lines)
    return [line for line in plain if LOG_PROBLEM_PATTERN.match(line)]


def process_stacks(pid: int) -> str:
    """The threads of the process as process_stacks.py prints them; a walker that fails or hangs gives what it got and says so."""
    try:
        done = subprocess.run([sys.executable, str(STACKS_SCRIPT), str(pid)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=STACKS_TIMEOUT, check=False)
    except subprocess.TimeoutExpired as error:
        return f"{(error.output or b'').decode(errors='replace')}(the stacks took more than {STACKS_TIMEOUT:g} s)"
    except OSError as error:
        return f"(no stacks: {error})"
    text = done.stdout.decode(errors="replace").rstrip()
    return text if done.returncode == 0 else f"{text}\n(the stack walker exited with code {done.returncode})"


def build_app_command(exe: Path, port: int, headless: bool = True, manual_clock: bool = True, extra: Sequence[str] = ()) -> list[str]:
    """The command line that runs `exe` with the control API on `port` (flags: src/Modules/RemoteControl/CLAUDE.md)."""
    command = [str(exe), "--control", f"--control-port={port}"]
    if headless:
        command.append("--headless")
    if manual_clock:
        command.append("--manual-clock")
    command.extend(extra)
    return command


class AppProcess:
    """One running app. Use it as a context manager or call stop(); the process is killed when it does not quit in time."""

    def __init__(self, command: list[str], cwd: Path | None = None, env: Mapping[str, str] | None = None):
        """`env` is the whole environment of the app; None leaves it this process's own."""
        self.command = command
        self.cwd = cwd
        self.env = env
        self._process: subprocess.Popen | None = None
        self._exit_code: int | None = None
        self._killed_after: float | None = None
        self._stacks = ""
        self._log_dir = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)  # Windows: a killed .bat leaves its child holding the log
        self.log_path = Path(self._log_dir.name) / "app.log"

    def __enter__(self) -> "AppProcess":
        self.start()
        return self

    def __exit__(self, *exc_info: object) -> None:
        self.stop()

    @property
    def exit_code(self) -> int | None:
        """None while the app runs (or was never started)."""
        return self._exit_code if self._process is None else self._process.poll()

    @property
    def killed_after(self) -> float | None:
        """The seconds stop() waited before it killed the app; None when it did not have to, so `exit_code` is the app's own."""
        return self._killed_after

    def exit_report(self, subject: str = "the app") -> str:
        """How the app ended after a `quit`, for a failure message; a kill comes with the threads it had then, on the lines below."""
        if self._killed_after is None:
            return f"{subject} exited with code {self.exit_code} after quit"
        return f"{subject} did not exit within {self._killed_after:g} s after quit and was killed\n--- threads at the kill ---\n{self._stacks}"

    def start(self) -> None:
        self._killed_after = None
        self._stacks = ""
        try:
            with open(self.log_path, "wb") as log:
                self._process = subprocess.Popen(self.command, cwd=self.cwd, env=self.env, stdout=log, stderr=subprocess.STDOUT)
        except OSError as error:
            raise AppLaunchError(f"cannot start {self.command[0]}: {error}") from error

    def connect(self, port: int, timeout: float = DEFAULT_STARTUP_TIMEOUT, name: str | None = None) -> BagiControlClient:
        """Retries until the app listens on `port`; fails at once when the app exits instead. `name` is the client's (BagiControlClient)."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self._process is None or self._process.poll() is not None:
                raise AppLaunchError(f"the app exited with code {self.exit_code} before the control API was up\n--- app log (tail) ---\n{self.log_tail()}")
            client = BagiControlClient(port=port, timeout=timeout, name=name)
            try:
                client.connect()
                return client
            except (ConnectionRefusedError, ConnectionResetError):
                time.sleep(CONNECT_RETRY_SECONDS)
        raise AppLaunchError(f"the control API did not come up in {timeout} s\n--- app log (tail) ---\n{self.log_tail()}")

    def log_tail(self, lines: int = LOG_TAIL_LINES) -> str:
        return log_tail(self.log_path, lines)

    def log_problems(self) -> list[str]:
        return log_problems(self.log_path)

    def port_taken(self) -> bool:
        """The app logged that it could not listen on one of its ports."""
        try:
            return PORT_TAKEN_MARKER in self.log_path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return False

    def wait_for_exit(self, timeout: float) -> None:
        """Gives a running app `timeout` seconds to end by itself; does not kill it."""
        if self._process is not None:
            try:
                self._process.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                pass

    def stop(self, timeout: float = DEFAULT_SHUTDOWN_TIMEOUT) -> int | None:
        """Waits `timeout` seconds for the app to exit (after a `quit` call), then kills it; 0 kills at once. Gives the exit code.
        An app that overran a `timeout` above 0 has its threads read before the kill (`exit_report`).

        The log stays readable afterwards; it goes away with this object.
        """
        process = self._process
        if process is None:
            return None
        try:
            process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            stacks = process_stacks(process.pid) if timeout > 0 else ""
            if process.poll() is None:  # it may have exited while its threads were read
                process.kill()
                process.wait()
                self._killed_after = timeout
                self._stacks = stacks
        self._process = None
        self._exit_code = process.returncode
        return self._exit_code


def launch_app(
    command: Callable[[], Sequence[str]], ready: Callable[[AppProcess], Ready], cwd: Path | None = None, env: Mapping[str, str] | None = None
) -> tuple[AppProcess, Ready]:
    """Starts the app `command()` builds and hands it to `ready`, which returns once the app serves what the caller needs; gives the process,
    which the caller stops, and what `ready` returned.

    free_port() frees a port before the app binds it, so another process may take it meanwhile: when the start fails and the log says so, the
    app is started once more. `command` therefore takes fresh ports on every call. `ready` has to fail for every port the app listens on: the
    control port is bound before the MCP port, so a taken MCP port ends an app that has accepted a control connection already.

    Any failure is an AppLaunchError with the end of the log.
    """
    for attempt in range(1, PORT_ATTEMPTS + 1):
        process = AppProcess(list(command()), cwd=cwd, env=env)
        try:
            process.start()
            return process, ready(process)
        except Exception as error:
            process.wait_for_exit(FAILED_START_GRACE_SECONDS)
            process.stop(0)
            if attempt < PORT_ATTEMPTS and process.port_taken():
                # stderr: the MCP server of these tools speaks its protocol on stdout
                print("the port was taken by another process before the app could bind it; retrying once on another port", file=sys.stderr, flush=True)
                continue
            if isinstance(error, AppLaunchError):
                raise
            raise AppLaunchError(f"{error}\n--- app log (tail) ---\n{process.log_tail()}") from error
        except BaseException:
            process.stop(0)
            raise
    raise AssertionError("unreachable")
