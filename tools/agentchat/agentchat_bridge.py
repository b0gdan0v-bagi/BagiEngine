#!/usr/bin/env python3
"""
The agent chat's link to the editor (tools/agentchat/CLAUDE.md): a client of the editor's control API that pulls the user's messages
of the Chat panel and runs them on a backend.

    python3 tools/agentchat/agentchat_bridge.py [--backend fake|claude_code|agent_sdk] [--settings FILE] [--host 127.0.0.1] [--port 8765] [--exit-with-editor] [--log FILE]

Start the editor with --control first (or after: the bridge waits and reconnects). Every POLL_S it calls `agentchat_poll` (naming the turn it runs, so the editor notices a restart); the answer
hands over a request once, a cancel while the user's Stop is asked, a reset once after Clear and a shutdown once. A request runs on the
backend on a worker thread; its text, tool calls and end go back as `agentchat_delta`, `agentchat_tool` and `agentchat_done`. The
contract is the editor's (src/Widgets/AgentChat/CLAUDE.md in the engine). Ctrl+C stops the bridge and cancels a run in work;
`--exit-with-editor` also ends it when the editor goes away; the panel's Start passes it and `--log`.
"""

import argparse
import math
import queue
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import agentchat_settings  # noqa: E402
from agentchat_backend import Backend, BackendError, Cancelled, Delta, Usage  # noqa: E402
from agentchat_backends import make_backend  # noqa: E402
from bagi_control_client import DEFAULT_HOST, DEFAULT_PORT, BagiControlClient, ConnectionClosed, ControlError  # noqa: E402

POLL_S = 0.25
RECONNECT_S = 2.0
# How long a bridge started by the editor waits for that editor's control API before it gives up
FIRST_CONNECT_S = 60.0
# What the editor's activity journal calls the bridge
CLIENT_NAME = "agentchat"
# The editor answers with this while the Chat panel has never been created (Game mode, an editor without the panel)
UNKNOWN_METHOD = "unknown_method"
STATE_READY = "ready"
STATE_BUSY = "busy"
STATE_NOT_CONFIGURED = "not_configured"
STATUS_OK = "ok"
STATUS_FAILED = "failed"
STATUS_CANCELLED = "cancelled"


class ShutdownRequested(Exception):
    """The editor asked the bridge to exit."""


def _summed_usage(reports: list[Usage]) -> dict[str, int | float]:
    """The wire `usage` of a run: each member is the sum of what the reports gave; a member nobody gave, or only gave as a number the editor would refuse
    (negative, not finite), is left out, because the editor refuses a whole `agentchat_done` over one bad member."""
    members = {"inputTokens": "input_tokens", "outputTokens": "output_tokens", "costUsd": "cost_usd"}
    summed: dict[str, int | float] = {}
    for key, attribute in members.items():
        numbers = [number for number in (getattr(report, attribute) for report in reports) if _usable(number)]
        if numbers:
            summed[key] = sum(numbers)
    return summed


def _usable(number) -> bool:
    return isinstance(number, (int, float)) and not isinstance(number, bool) and math.isfinite(number) and number >= 0


class Bridge:
    """One editor connection. `tick()` is one pass: forward what the worker reported, poll, act on the answer. The client and the backend
    are injected, so a test drives it without sockets or a model."""

    def __init__(self, client, backend: Backend, log=print):
        self.client = client
        self.backend = backend
        self.log = log
        self._worker = None
        self._turn = None  # the turn the worker runs
        self._cancel = threading.Event()
        self._reports = queue.Queue()  # (method, params) of the worker, forwarded by the thread that owns the client

    @property
    def busy(self):
        return self._worker is not None

    def tick(self):
        """Returns the seconds to wait before the next tick."""
        self._forward_reports()
        # The turn this process runs, so an editor that shows another one as running knows the sidecar was restarted (0: none). Said before this poll's
        # own request is taken, so the turn it hands over is never the one that is failed
        params = {"state": STATE_BUSY if self.busy else STATE_READY, "backend": self.backend.name, "turn": self._turn or 0}
        problem = None if self.busy else self.backend.configuration_problem()
        if problem:
            params["state"] = STATE_NOT_CONFIGURED
            params["reason"] = problem
        answer = self.client.call("agentchat_poll", params)
        self.client.events.clear()  # pushes of the game (state_changed) are not ours
        if answer.get("shutdown"):
            self.stop()
            raise ShutdownRequested()
        if answer.get("reset"):
            self.backend.reset()
        request = answer.get("request")
        if request:
            self._start(request)
        cancel = answer.get("cancel")
        if cancel is not None:
            self._cancel_turn(cancel)
        self._forward_reports()
        return POLL_S

    def _start(self, request):
        turn = request["turn"]
        if self.busy:
            self.log(f"turn {turn}: refused, turn {self._turn} is still running")
            self.client.call("agentchat_done", {"turn": turn, "status": STATUS_FAILED, "error": "the sidecar is busy with another turn"})
            return
        problem = self.backend.configuration_problem()
        if problem:
            self.log(f"turn {turn}: refused, {problem}")
            self.client.call("agentchat_done", {"turn": turn, "status": STATUS_FAILED, "error": problem})
            return
        self._turn = turn
        self._cancel = threading.Event()
        self.log(f"turn {turn}: {len(request['text'])} characters")
        self._worker = threading.Thread(target=self._run, args=(turn, request["text"], self._cancel), daemon=True)
        self._worker.start()

    def _cancel_turn(self, turn):
        if turn == self._turn:
            self._cancel.set()
            return
        # The editor waits for a turn this process never ran (the bridge was restarted within the editor's timeout): the answer is all
        # that ends it
        self.log(f"turn {turn}: cancelled, this sidecar does not run it")
        self.client.call("agentchat_done", {"turn": turn, "status": STATUS_CANCELLED})

    def _run(self, turn, text, cancel):
        usage = []

        def emit(event):
            if isinstance(event, Usage):
                usage.append(event)
                return
            if isinstance(event, Delta):
                if event.text:
                    self._reports.put(("agentchat_delta", {"turn": turn, "text": event.text}))
                return
            params = {"turn": turn, "call": event.call, "name": event.name, "state": event.state}
            if event.summary is not None:
                params["summary"] = event.summary
            self._reports.put(("agentchat_tool", params))

        done = {"turn": turn, "status": STATUS_OK}
        try:
            self.backend.run(text, emit, cancel)
        except Cancelled:
            done = {"turn": turn, "status": STATUS_CANCELLED}
        except BackendError as error:
            done = {"turn": turn, "status": STATUS_FAILED, "error": str(error)}
        except Exception as error:  # a bug of ours must still end the turn in the editor
            done = {"turn": turn, "status": STATUS_FAILED, "error": f"{type(error).__name__}: {error}"}
        for numbers in usage:
            self.log(f"turn {turn}: usage: {numbers.input_tokens} input tokens, {numbers.output_tokens} output tokens, cost {numbers.cost_usd} USD")
        summed = _summed_usage(usage)
        if summed:
            done["usage"] = summed
        self._reports.put(("agentchat_done", done))

    def _pending_reports(self):
        """What the worker reported since the last pass, the consecutive deltas of a turn joined into one call."""
        reports = []
        while True:
            try:
                method, params = self._reports.get_nowait()
            except queue.Empty:
                return reports
            if reports and method == "agentchat_delta" and reports[-1][0] == method and reports[-1][1]["turn"] == params["turn"]:
                reports[-1] = (method, {**params, "text": reports[-1][1]["text"] + params["text"]})
            else:
                reports.append((method, params))

    def _forward_reports(self):
        for method, params in self._pending_reports():
            # A report the editor refuses is dropped: the turn goes on, and its end must still be sent and the worker released
            try:
                self.client.call(method, params)
            except ControlError as error:
                self.log(f"turn {params['turn']}: the editor refused {method}: {error}")
            if method == "agentchat_done":
                self.log(f"turn {params['turn']}: {params['status']}" + (f": {params['error']}" if params.get("error") else ""))
                self._worker.join()
                self._worker = None
                self._turn = None

    def stop(self):
        """Cancels the run in work and waits for its worker (Ctrl+C, a lost editor); what it still reports is dropped."""
        if self._worker is not None:
            self._cancel.set()
            self._worker.join()
            self._worker = None
            self._turn = None
        self._reports = queue.Queue()


def serve(host, port, backend, log=print, exit_with_editor=False, clock=time.monotonic):
    announced = False
    waiting_since = clock()
    while True:
        client = BagiControlClient(host, port, name=CLIENT_NAME)
        try:
            client.connect()
        except (OSError, ConnectionClosed, ControlError):  # the last two: an editor that goes away while it is told the name
            if exit_with_editor and clock() - waiting_since >= FIRST_CONNECT_S:
                log(f"no editor on {host}:{port}: exiting")
                return
            if not announced:
                log(f"waiting for the editor's control API on {host}:{port} (start the editor with --control)")
                announced = True
            time.sleep(RECONNECT_S)
            continue
        log(f"connected to the editor on {host}:{port}")
        announced = False
        bridge = Bridge(client, backend, log=log)
        try:
            last_error = None
            while True:
                try:
                    time.sleep(bridge.tick())
                    last_error = None
                except ControlError as error:
                    # No Chat panel yet is expected; any other refusal is told once per kind and waited out, never a crash
                    message = "the editor has no Agent Chat panel yet (Game mode?): waiting" if error.code == UNKNOWN_METHOD else f"the editor refused: {error}"
                    if message != last_error:
                        log(message)
                        last_error = message
                    time.sleep(RECONNECT_S)
        except ShutdownRequested:
            log("the editor asked the sidecar to stop: exiting")
            return
        except (ConnectionClosed, OSError) as error:
            bridge.stop()
            if exit_with_editor:
                log(f"the editor went away ({error}): exiting")
                return
            log(f"the editor went away ({error}); reconnecting")
        except KeyboardInterrupt:
            bridge.stop()
            raise
        finally:
            client.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", default=DEFAULT_HOST)
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"the editor's control port (default {DEFAULT_PORT})")
    parser.add_argument("--backend", choices=agentchat_settings.BACKENDS, help=f"the backend (default: the one of {agentchat_settings.LOCAL_SETTINGS.name})")
    parser.add_argument("--settings", type=Path, help=f"the settings file (default {agentchat_settings.LOCAL_SETTINGS.name} next to this script); the checks give theirs")
    parser.add_argument("--exit-with-editor", action="store_true", help="exit when the editor goes away (the panel started this bridge)")
    parser.add_argument("--log", type=Path, help="append the bridge's lines to this file (the panel starts it without a console)")
    args = parser.parse_args(argv)
    if args.log:
        args.log.parent.mkdir(parents=True, exist_ok=True)
        # pythonw has no stdout at all: everything the bridge and its errors print goes to the file
        sys.stdout = sys.stderr = open(args.log, "a", encoding="utf-8", buffering=1)
        print(f"--- bridge {time.strftime('%Y-%m-%d %H:%M:%S')} for the editor on port {args.port}")
    try:
        settings = agentchat_settings.load_settings(args.settings)
    except agentchat_settings.SettingsError as error:
        print(f"agentchat: {error}", file=sys.stderr)
        return 2
    backend = make_backend(args.backend or settings.backend, settings, args.host, args.port)
    try:
        serve(args.host, args.port, backend, exit_with_editor=args.exit_with_editor)
    except KeyboardInterrupt:
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
