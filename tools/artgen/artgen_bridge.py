#!/usr/bin/env python3
"""
The generation service's link to the editor (tools/artgen/CLAUDE.md, "The editor bridge"): a client of the editor's control API that
pulls requests of the Generate panel and runs them with artgen_service.

    python3 tools/artgen/artgen_bridge.py [--host 127.0.0.1] [--port 8765] [--generator comfyui|fake] [--url URL] [--exit-with-editor]
                                          [--engine <an app executable>] [--blender <Blender>]

Start the editor with --control first (or after: the bridge waits and reconnects). Every POLL_S it calls `artgen_poll` with the
providers' statuses and the app's presets; the answer gives the app root, a new request once and a cancel once. A request runs on
the generator of its preset's provider, on a worker thread; its progress, each image and the end go back as `artgen_progress`,
`artgen_image` and `artgen_done`, and what a paid run may cost and did cost as `artgen_spend_report`. A setup action of the
panel (`setup`: Plan, Install, Start, Stop of the local generator, artgen_setup.py) runs the same way and reports with
`artgen_setup_report`. The contract is the editor's (src/Widgets/ArtGen/CLAUDE.md in the engine). Ctrl+C stops the bridge and
cancels a run in work; `--exit-with-editor` (the panel's Start the service) also ends it when the editor goes away. `--engine`
judges the models of every run and `--blender` cleans them (tools/artgen/model3d/CLAUDE.md).
"""

import argparse
import queue
import re
import sys
import threading
import time
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import artgen_blender  # noqa: E402
import artgen_comfyui  # noqa: E402
import artgen_model  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_reference  # noqa: E402
import artgen_service  # noqa: E402
import artgen_setup  # noqa: E402
import artgen_spend  # noqa: E402
import artgen_store  # noqa: E402
import comfyui_check  # noqa: E402
from artgen_generators import Cancelled, GenerationError, GeneratorState, GeneratorStatus  # noqa: E402
from bagi_control_client import DEFAULT_HOST, DEFAULT_PORT, BagiControlClient, ConnectionClosed, ControlError  # noqa: E402

POLL_S = 0.5
BUSY_TICK_S = 0.1
STATUS_REFRESH_S = 5.0
# How long a refresh waits for the statuses, all of them together; far under the silence after which the editor counts the service gone
STATUS_WAIT_S = 1.0
RECONNECT_S = 2.0
# How long a bridge started by the editor waits for that editor's control API before it gives up
FIRST_CONNECT_S = 60.0
# What the editor's activity journal calls the bridge
CLIENT_NAME = "artgen"
# The editor answers with this while the Generate panel has never been created (Play mode, an editor without the panel)
UNKNOWN_METHOD = "unknown_method"
# The name rule of the editor's sets (ArtGenAccept IsValidSpriteName): one segment of a set's folder, a file stem
NAME_SEGMENT = re.compile(r"[A-Za-z0-9_-]{1,64}")


class ShutdownRequested(Exception):
    """The editor's panel asked the bridge to exit (Disconnect)."""


def load_request_preset(request, app_root):
    """The preset of a request: a name (the app's file, else the engine's starter) or the form's content inline, checked by the
    same rules as a file; a draft is named `draft` in the provenance."""
    preset = request.get("preset")
    if isinstance(preset, dict):
        label = f"the draft of '{request.get('presetName')}'" if request.get("presetName") else "the draft"
        return artgen_preset.parse_preset(preset, artgen_preset.DRAFT, app_root, label=label, source=artgen_preset.DRAFT)
    if isinstance(preset, str):
        return artgen_preset.find_preset(preset, app_root)
    raise artgen_service.RequestError("the request names no preset")


def check_name(value, what):
    if not isinstance(value, str) or not NAME_SEGMENT.fullmatch(value) or artgen_store.is_device_name(value):
        raise artgen_service.RequestError(f"{what} {value!r} is not 1 to 64 of A-Z a-z 0-9 _ -, no Windows device name")
    return value


def optional_int(request, key):
    """The integer a request's `key` holds, or None when it has none; a bool, a float or text is refused naming the key (the
    range is not checked)."""
    value = request.get(key)
    if value is not None and type(value) is not int:
        raise artgen_service.RequestError(f"{key} {value!r} is not an integer")
    return value


def provider_row(spec, generator, status, ledger):
    """A provider as the poll lists it; a paid one with its price and what was spent."""
    model = status.details.get("model")
    price = generator.price()
    paid = {} if price is None else {"price": {"perImage": price}, "spend": artgen_spend.spend_status(ledger)}
    return {"name": spec.name, "title": spec.title, "state": status.state, "reason": status.reason, **({"model": model} if model else {}),
            "workflows": spec.has_workflows, "capabilities": spec.capabilities.to_json(), "inputs": spec.inputs(), **paid}


def preset_price(generator, preset):
    """The `price` of a preset's row: of its own settings and reference pictures, on a paid generator; {} on a free one."""
    pictures = len(artgen_reference.images_of(preset.reference)) if preset.reference else 0
    price = None if generator is None else generator.price(preset.settings, pictures)
    return {} if price is None else {"price": {"perImage": price}}


def resolve_out_dir(app_root, out_dir):
    """The folder of a request's `outDir`: a relative, `/`-separated path of names under `<app root>/artgen/out`. Anything else (an
    absolute path, a drive, `..`, a backslash, an empty segment) is refused, so a request can never write outside the app's out folder."""
    base = Path(app_root) / "artgen" / "out"
    if out_dir is None:
        return base
    if not isinstance(out_dir, str):
        raise artgen_service.RequestError(f"outDir {out_dir!r} is not a path")
    for segment in out_dir.split("/"):
        check_name(segment, f"a segment of outDir {out_dir!r}:")
    return base.joinpath(*out_dir.split("/"))


class StatusProbe:
    """The status of one generator for the poll, which must not wait for it: status() runs on a thread of its own, one at a time, and
    `latest` holds its last answer."""

    def __init__(self, generator):
        self.generator = generator
        self.latest = GeneratorStatus(generator.unanswered, "the status is not known yet")
        self._thread = None

    def start(self):
        if self._thread is None or not self._thread.is_alive():
            self._thread = threading.Thread(target=self._ask, daemon=True)
            self._thread.start()

    def wait(self, deadline):
        """After start(): until the answer is there, or the time.monotonic() of `deadline`."""
        self._thread.join(max(0.0, deadline - time.monotonic()))

    def _ask(self):
        try:
            self.latest = self.generator.status()
        except Exception as error:  # a bug of one provider must not stop the polls of all
            self.latest = GeneratorStatus(self.generator.unanswered, f"{type(error).__name__}: {error}")


class Bridge:
    """One editor connection. `tick()` is one pass: refresh the statuses when due, poll, start or cancel a run, forward what the worker
    reported. The client, the generators (artgen_providers.Providers, or a single generator) and the clock are injected, so a test
    drives it without sockets or a GPU."""

    def __init__(self, client, generators, clock=time.monotonic, log=print, setup=None, ledger=None, engine_program=None, blender_program=None):
        self.client = client
        self.instance = uuid.uuid4().hex  # of this connection's bridge: a reconnect is another, which holds none of its runs
        self.engine_program = engine_program  # judges the models of every run; never taken from a request
        self.blender_program = blender_program  # cleans them (artgen_blender.py); never taken from a request either: it is run
        self.ledger = ledger or artgen_spend.Ledger()  # of what paid providers spend
        self.providers = generators if isinstance(generators, artgen_providers.Providers) else artgen_providers.Providers([generators])
        self._probes = {}  # generator -> its StatusProbe: one generator may serve several providers
        self.setup = setup  # artgen_setup.LocalSetup or a fake; None refuses every setup action
        self.clock = clock
        self.log = log
        self.app_root = None
        self._status = None
        self._presets = []
        self._workflows = []
        self._choices = None  # the generator's combo values, asked once it is ready
        self._status_at = None
        self._worker = None
        self._run_id = None
        self._run_spent = False  # the run in work told what it spent: the statuses are stale after it
        self._cancel = threading.Event()
        self._reports = queue.Queue()
        self._setup_worker = None
        self._setup_id = None
        self._setup_cancel = threading.Event()

    @property
    def busy(self):
        return self._worker is not None or self._setup_worker is not None

    def _statuses(self):
        """{generator: the newest status there is} of every generator of a provider and of the default one."""
        generators = dict.fromkeys([self.providers.default, *(generator for _, generator in self.providers.all())])
        probes = {generator: self._probes.setdefault(generator, StatusProbe(generator)) for generator in generators}
        for probe in probes.values():
            probe.start()
        deadline = time.monotonic() + STATUS_WAIT_S
        for probe in probes.values():
            probe.wait(deadline)
        return {generator: probe.latest for generator, probe in probes.items()}

    def _refresh_status(self):
        statuses = self._statuses()
        default = self.providers.default
        status = statuses[default]
        ready = status.state == GeneratorState.READY
        info = default.info() if ready else {"name": default.name}
        self._status = {"state": status.state, "reason": status.reason, "generator": " ".join(str(v) for v in (info.get("name"), info.get("version")) if v)}
        # Whether the panel's Stop can end it: only a ComfyUI started by the setup actions, never one started by hand
        self._status["startedHere"] = bool(self.setup is not None and ready and self.setup.started_here())
        self._status["providers"] = [provider_row(spec, generator, statuses[generator], self.ledger) for spec, generator in self.providers.all()]
        if not ready:
            self._choices = None
        elif self._choices is None:
            self._choices = default.choices()
        self._presets = []
        self._workflows = []
        if self.app_root:
            for name, preset in artgen_preset.find_presets(self.app_root).items():
                if isinstance(preset, Exception):
                    entry = {"name": name, "title": name, "source": getattr(preset, "source", "app"), "error": str(preset)}
                    if isinstance(getattr(preset, "data", None), dict):
                        entry["preset"] = preset.data
                        provider = preset.data.get(artgen_preset.PROVIDER_KEY, artgen_preset.DEFAULT_PROVIDER)
                        if isinstance(provider, str):
                            entry["provider"] = provider
                    self._presets.append(entry)
                else:
                    self._presets.append({"name": name, "title": preset.title, "source": preset.source, "kind": preset.kind,
                                          "provider": preset.provider, "preset": preset.data,
                                          **preset_price(self.providers.get(preset.provider), preset)})
            for name, workflow in artgen_comfyui.find_workflows(self.app_root).items():
                if isinstance(workflow, Exception):
                    self._workflows.append({"name": name, "error": str(workflow)})
                else:
                    self._workflows.append(workflow.describe(self._choices))
        self._status_at = self.clock()

    def tick(self):
        """Returns the seconds to wait before the next tick."""
        if self._status_at is None or self.clock() - self._status_at >= STATUS_REFRESH_S:
            self._refresh_status()
        self._forward_reports()
        # What is held, until its end was reported: the editor ends what this bridge lost and cancels what it no longer runs
        held = {"instance": self.instance}
        if self._run_id is not None:
            held["run"] = self._run_id
        if self._setup_id is not None:
            held["setup"] = self._setup_id
        answer = self.client.call("artgen_poll", {**self._status, "presets": self._presets, "workflows": self._workflows, **held})
        self.client.events.clear()  # pushes of the game (state_changed) are not ours
        if answer.get("shutdown"):
            self.stop()
            raise ShutdownRequested()
        if answer.get("refresh"):
            self._status_at = None  # the editor saved a preset: look at the files again on the next tick
        root = answer.get("appRoot") or None
        if root != self.app_root:
            self.app_root = root
            self._status_at = None  # the presets are the new game's
        request = answer.get("request")
        if request and not self.busy:
            self._start(request)
        if answer.get("cancel") is not None and answer.get("cancel") == self._run_id:
            self._cancel.set()
        setup = answer.get("setup")
        if setup and self._setup_worker is None:
            self._start_setup(setup)
        if answer.get("setupCancel") is not None and answer.get("setupCancel") == self._setup_id:
            self._setup_cancel.set()
        self._forward_reports()
        return BUSY_TICK_S if self.busy else POLL_S

    def _start(self, request):
        self._run_id = request["id"]
        self._run_spent = False
        self._cancel = threading.Event()
        preset = request.get("preset")
        named = preset if isinstance(preset, str) else f"a draft of '{request.get('presetName') or artgen_preset.DRAFT}'"
        self.log(f"request {self._run_id}: {request.get('count')} x '{request.get('subject')}' with preset {named}")
        self._worker = threading.Thread(target=self._run, args=(request, self._cancel), daemon=True)
        self._worker.start()

    def _run(self, request, cancel):
        run_id = request["id"]

        def progress(event):
            if event["kind"] in artgen_spend.MONEY_EVENTS:
                self.log(f"request {run_id}: {artgen_spend.describe(event)}")
                keys = {key: value for key, value in event.items() if key != "kind"}
                self._reports.put(("artgen_spend_report", {**keys, "id": run_id, "event": event["kind"]}))
                return
            if event["kind"] not in ("step", "image"):
                return
            report = {"id": run_id, "image": event["image"], "count": event["count"], "seed": event["seed"]}
            if event["kind"] == "step":
                self._reports.put(("artgen_progress", {**report, "step": event["step"], "steps": event["steps"]}))
            else:
                provenance = str(Path(event["path"]).with_name(Path(event["path"]).stem + artgen_service.PROVENANCE_SUFFIX))
                self._reports.put(("artgen_image", {**report, "path": event["path"], "provenance": provenance, "kind": event.get("output", "image")}))

        done = {"id": run_id, "status": "ok"}
        try:
            if not self.app_root:
                raise artgen_service.RequestError("the editor gave no app root")
            out_dir = resolve_out_dir(self.app_root, request.get("outDir"))
            name = request.get("name")
            name = "" if name is None else check_name(name, "name")
            preset = load_request_preset(request, self.app_root)
            generator = self.providers.get(preset.provider)
            if generator is None:
                raise artgen_service.RequestError(f"the service has no generator for the provider '{preset.provider}'")
            count = int(request.get("count") or 1)
            min_pass = optional_int(request, "minPass")
            # Not left to the service: its message names its own field, not the key of the request
            if min_pass is not None and not 1 <= min_pass <= count:
                raise artgen_service.RequestError(f"minPass must be 1 to the count ({count}), not {min_pass}")
            service_request = artgen_service.Request(
                preset, request.get("subject", ""), count, request.get("seed"), out_dir, name,
                request.get("reference"), Path(self.app_root), min_pass=min_pass, extra=optional_int(request, "extra"),
                max_cost=request.get("maxCost"), engine_program=self.engine_program, blender_program=self.blender_program,
            )
            artgen_service.generate(service_request, generator, progress, cancel, ledger=self.ledger)
        except Cancelled:
            done = {"id": run_id, "status": "cancelled"}
        except (artgen_preset.PresetError, artgen_service.RequestError, GenerationError) as error:
            done = {"id": run_id, "status": "failed", "error": str(error)}
        except Exception as error:  # a bug of ours must still end the run in the editor
            done = {"id": run_id, "status": "failed", "error": f"{type(error).__name__}: {error}"}
        self._reports.put(("artgen_done", done))

    def _start_setup(self, setup):
        self._setup_id = setup["id"]
        self._setup_cancel = threading.Event()
        self.log(f"setup {self._setup_id}: {setup.get('action')}")
        self._setup_worker = threading.Thread(target=self._run_setup, args=(setup, self._setup_cancel), daemon=True)
        self._setup_worker.start()

    def _run_setup(self, setup, cancel):
        setup_id = setup["id"]

        def emit(event):
            if event.get("event") in ("plan", "step", "progress", "log"):
                self._reports.put(("artgen_setup_report", {**event, "id": setup_id}))

        done = {"id": setup_id, "event": "done", "ok": True}
        try:
            if self.setup is None:
                raise artgen_setup.SetupError("this service has no local generator to set up (--generator fake?)")
            self.setup.run(setup.get("action"), emit, cancel)
        except artgen_setup.SetupError as error:
            done = {"id": setup_id, "event": "done", "ok": False, "error": str(error)}
        except Exception as error:  # a bug of ours must still end the action in the editor
            done = {"id": setup_id, "event": "done", "ok": False, "error": f"{type(error).__name__}: {error}"}
        self._reports.put(("artgen_setup_report", done))

    def _forward_reports(self):
        while True:
            try:
                method, params = self._reports.get_nowait()
            except queue.Empty:
                return
            if method == "artgen_spend_report":
                self._forward_spend(params)
                continue
            self.client.call(method, params)
            if method == "artgen_setup_report" and params.get("event") == "done":
                self.log(f"setup {params['id']}: " + ("ok" if params["ok"] else f"failed: {params.get('error')}"))
                self._setup_worker.join()
                self._setup_worker = None
                self._setup_id = None
                self._status_at = None  # the generator's state has changed
            if method == "artgen_done":
                self.log(f"request {params['id']}: {params['status']}" + (f": {params['error']}" if params.get("error") else ""))
                self._worker.join()
                self._worker = None
                self._run_id = None
                if self._run_spent:
                    self._status_at = None  # what was spent today has moved

    def _forward_spend(self, params):
        """A money report only informs: one the editor refuses (an older build has no such method) is dropped, the run and the other
        reports go on."""
        self._run_spent = self._run_spent or params["event"] == artgen_spend.SPENT_EVENT
        try:
            self.client.call("artgen_spend_report", params)
        except ControlError as error:
            self.log(f"request {params['id']}: the editor took no report of the {params['event']}: {error}")

    def stop(self):
        """Cancels a run or an install in work and waits for its worker (Ctrl+C, a lost editor)."""
        if self._setup_worker is not None:
            self._setup_cancel.set()
            self._setup_worker.join()
            self._setup_worker = None
            self._setup_id = None
        if self._worker is not None:
            self._cancel.set()
            self._worker.join()
            self._worker = None
            self._run_id = None
            self._reports = queue.Queue()


def serve(host, port, generators, log=print, setup=None, exit_with_editor=False, clock=time.monotonic, engine_program=None,
          blender_program=None):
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
        bridge = Bridge(client, generators, log=log, setup=setup, engine_program=engine_program, blender_program=blender_program)
        try:
            waiting_for_panel = False
            while True:
                try:
                    time.sleep(bridge.tick())
                    waiting_for_panel = False
                except ControlError as error:
                    if error.code != UNKNOWN_METHOD:
                        raise
                    if not waiting_for_panel:
                        log("the editor has no Generate panel yet (Play mode?): waiting")
                        waiting_for_panel = True
                    time.sleep(RECONNECT_S)
        except ShutdownRequested:
            log("the editor asked the service to stop: exiting")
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
    parser.add_argument("--generator", default="comfyui", choices=["comfyui", "fake"])
    parser.add_argument("--url", help="the ComfyUI address (default: COMFYUI_URL, local.json, the local one)")
    parser.add_argument("--exit-with-editor", action="store_true", help="exit when the editor goes away (the panel started this bridge)")
    parser.add_argument("--log", type=Path, help="append the bridge's lines to this file (the panel starts it without a console)")
    parser.add_argument("--engine", help="the app executable that judges a model (default: engineProgram of local.json)")
    parser.add_argument("--blender", help="the Blender program that cleans a model (default: blenderProgram of local.json, PATH)")
    args = parser.parse_args(argv)
    if args.log:
        args.log.parent.mkdir(parents=True, exist_ok=True)
        # pythonw has no stdout at all: everything the bridge and its errors print goes to the file
        sys.stdout = sys.stderr = open(args.log, "a", encoding="utf-8", buffering=1)
        print(f"--- bridge {time.strftime('%Y-%m-%d %H:%M:%S')} for the editor on port {args.port}")
    setup = artgen_setup.LocalSetup(comfyui_check.resolve_url(args.url)) if args.generator == "comfyui" else None
    try:
        providers = artgen_providers.make_providers(args.generator, args.url)
        serve(args.host, args.port, providers, setup=setup, exit_with_editor=args.exit_with_editor,
              engine_program=artgen_model.engine_program(args.engine), blender_program=artgen_blender.find_blender(args.blender))
    except KeyboardInterrupt:
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
