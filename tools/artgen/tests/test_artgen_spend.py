"""What a paid provider may spend: the refusals before anything is written, the limits of a run and of a day over the shared ledger,
what a failed or cancelled call is charged, and what the provenance, the command line and the poll tell. The settings and the ledger
of every test are temporary files."""

import json
import os
import signal
import sys
import threading
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_bridge  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_service  # noqa: E402
import artgen_spend  # noqa: E402
import comfyui_check  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from artgen_generators import Cancelled, Cost, FakeGenerator, FakeSession, GenerationError  # noqa: E402
from test_artgen import AlwaysCut, game, preset_of  # noqa: E402,F401
from test_artgen_bridge import FakeEditor, run_until  # noqa: E402

DAY = "2026-01-02"
USAGE = {"total_output_tokens": 1000}


@pytest.fixture(autouse=True)
def money(tmp_path, monkeypatch):
    """Temporary settings (absent: the default limits) and a temporary ledger, never the machine's."""
    settings, ledger = tmp_path / "local.json", tmp_path / "home" / "spend.json"
    monkeypatch.setattr(comfyui_check, "LOCAL_SETTINGS", settings)
    monkeypatch.setattr(artgen_spend, "LEDGER_FILE", ledger)

    class Money:
        def limits(self, per_run=None, per_day=None):
            values = {"spendLimitPerRun": per_run, "spendLimitPerDay": per_day}
            settings.write_text(json.dumps({key: value for key, value in values.items() if value is not None}), encoding="utf-8")

        def ledger(self, **keys):
            return artgen_spend.Ledger(ledger, today=lambda: DAY, **keys)

        def spent(self):
            """USD over every day of the file: the command line counts on the real date."""
            days = json.loads(ledger.read_text(encoding="utf-8"))["spentMicroUsd"] if ledger.exists() else {}
            return sum(days.values()) / artgen_spend.MICROS

        def spend(self, usd):
            with self.ledger().change() as days:
                days[DAY] = days.get(DAY, 0) + int(usd * artgen_spend.MICROS)

    result = Money()
    result.settings, result.path = settings, ledger
    return result


class PaidSession(FakeSession):
    def estimate(self):
        return self.generator.estimate

    def run(self, seed, on_progress=None, cancel=None):
        self.generator.cancels.append(cancel)
        output = super().run(seed, on_progress, cancel)
        output.cost = self.generator.cost
        return output


class Paid(FakeGenerator):
    """The fake as a paid provider; `during(seed)` runs inside each call."""

    def __init__(self, estimate=0.04, cost=Cost(0.03, USAGE), during=None, **keys):
        super().__init__(**keys)
        self.estimate, self.cost, self.during = estimate, cost, during
        self.cancels = []

    def price(self, settings=None, pictures=0):
        return self.estimate

    def open(self, job):
        return PaidSession(self, job, None)

    def render(self, job, seed, on_progress=None, cancel=None):
        images = super().render(job, seed, on_progress, cancel)
        if self.during:
            self.during(seed)
        return images


class PaidAlwaysCut(Paid, AlwaysCut):
    """Every picture fails its checks, so a preset with extras keeps asking."""

    def render(self, job, seed, on_progress=None, cancel=None):
        self.seeds.append(seed)
        return AlwaysCut().render(job, seed)


def run(game, money, generator, count=1, out=None, cancel=None, events=None, **keys):
    request = artgen_service.Request(preset_of(game), "rook", count, 10, out or game.parent / "o", **keys)
    on_progress = None if events is None else events.append
    return artgen_service.generate(request, generator, on_progress, cancel, ledger=money.ledger())


def money_events(events):
    return [event for event in events if event["kind"] not in ("step", "image")]


def test_a_paid_run_tells_the_price_first_records_each_cost_and_says_what_it_spent(game, money):
    events = []
    generator = Paid()
    results = run(game, money, generator, count=2, events=events)
    assert events[0] == {"kind": "estimate", "currency": "USD", "perImage": 0.04, "count": 2, "maxExtra": 0, "total": 0.08}
    assert events[-1] == {"kind": "spent", "currency": "USD", "amount": 0.06}
    for result in results:
        assert result.provenance["cost"] == {"currency": "USD", "amount": 0.03, "estimated": False, "usage": USAGE}
        assert json.loads(result.provenance_path.read_text(encoding="utf-8"))["cost"] == result.provenance["cost"]
    assert money.spent() == 0.06
    assert generator.cancels == [None, None]


@pytest.mark.parametrize("cost", [None, Cost(float("nan"), USAGE), Cost(-1.0, USAGE)])
def test_a_cost_the_provider_cannot_say_is_charged_at_the_estimate(game, money, cost):
    [result] = run(game, money, Paid(cost=cost))
    assert result.provenance["cost"] == {"currency": "USD", "amount": 0.04, "estimated": True, "usage": USAGE if cost else {}}
    assert money.spent() == 0.04


def test_a_free_provider_is_unaffected_by_limits_and_a_damaged_ledger(game, money):
    money.settings.write_text("{not json", encoding="utf-8")
    money.path.parent.mkdir()
    money.path.write_text("garbage", encoding="utf-8")
    events = []
    [result] = run(game, money, FakeGenerator(), events=events, max_cost=0)
    assert "cost" not in result.provenance and money_events(events) == []
    assert money.path.read_text(encoding="utf-8") == "garbage"


def assert_refused(game, money, generator, message, **keys):
    events = []
    with pytest.raises(artgen_spend.SpendError, match=message):
        run(game, money, generator, events=events, **keys)
    assert generator.seeds == [] and generator.jobs == [] and events == [] and not (game.parent / "o").exists()


def test_a_run_over_its_limit_is_refused_naming_price_limit_and_spend_before_anything(game, money):
    assert_refused(game, money, Paid(estimate=0.2), count=3,
                   message=r"3 files at up to \$0\.2000 each \(\$0\.6000\) cannot be paid: the run's limit is \$0\.5000 .*"
                           r"\$0\.0000 spent by this run, \$0\.0000 today")
    assert money.spent() == 0


def test_a_run_over_what_is_left_of_the_day_is_refused(game, money):
    money.spend(1.95)
    assert_refused(game, money, Paid(estimate=0.04), count=2,
                   message=r"the day's limit is \$2\.0000 \(spendLimitPerDay\), \$1\.9500 spent today")
    assert money.spent() == 1.95
    assert len(run(game, money, Paid(), count=1)) == 1


def test_yesterdays_spend_does_not_count_today(game, money):
    money.path.parent.mkdir()
    money.path.write_text(json.dumps({"format": 1, "spentMicroUsd": {"2026-01-01": 2_000_000}}), encoding="utf-8")
    run(game, money, Paid())
    assert json.loads(money.path.read_text(encoding="utf-8"))["spentMicroUsd"] == {"2026-01-01": 2_000_000, DAY: 30_000}


def test_sums_meet_a_limit_exactly(game, money):
    money.limits(per_run=0.3, per_day=0.3)
    assert len(run(game, money, Paid(estimate=0.1, cost=Cost(0.1)), count=3)) == 3
    assert money.spent() == 0.3


def test_max_cost_only_lowers_the_limit_of_a_run(game, money):
    assert_refused(game, money, Paid(estimate=0.2), count=3, max_cost=100.0, message=r"the run's limit is \$0\.5000")
    assert_refused(game, money, Paid(), count=2, max_cost=0.05, message=r"the run's limit is \$0\.0500")
    assert len(run(game, money, Paid(), count=1, max_cost=0.05)) == 1


@pytest.mark.parametrize("max_cost", [-0.1, float("nan"), float("inf"), True, "1"])
def test_a_bad_max_cost_is_refused_before_the_generator_is_touched(game, money, max_cost):
    generator = Paid()
    with pytest.raises(artgen_service.RequestError, match="max_cost must be a number of USD"):
        run(game, money, generator, max_cost=max_cost)
    assert generator.jobs == []


@pytest.mark.parametrize("settings", [
    "{not json", "[]", '{"spendLimitPerRun": "1"}', '{"spendLimitPerRun": -1}', '{"spendLimitPerDay": true}',
    '{"spendLimitPerDay": Infinity}', '{"spendLimitPerRun": NaN}', '{"spendLimitPerDay": null}',
])
def test_a_limit_that_cannot_be_understood_refuses_paid_runs(game, money, settings):
    money.settings.write_text(settings, encoding="utf-8")
    assert_refused(game, money, Paid(), message="local.json")


@pytest.mark.parametrize("content", [
    "", "garbage", "[]", '{"format": 2, "spentMicroUsd": {}}', '{"format": 1}', '{"format": 1, "spentMicroUsd": {"2026-01-02": -5}}',
    '{"format": 1, "spentMicroUsd": {"2026-01-02": 0.5}}',
])
def test_a_damaged_ledger_refuses_paid_runs_and_is_left_alone(game, money, content):
    money.path.parent.mkdir()
    money.path.write_text(content, encoding="utf-8")
    assert_refused(game, money, Paid(), message="spend ledger")
    assert money.path.read_text(encoding="utf-8") == content
    assert [p.name for p in money.path.parent.iterdir()] == ["spend.json"]


def test_a_ledger_that_cannot_be_written_refuses_paid_runs(game, money):
    money.path.parent.write_text("a file where the folder would be", encoding="utf-8")
    assert_refused(game, money, Paid(), message="cannot (read|write) the spend ledger")


def test_a_ledger_that_breaks_during_a_run_keeps_the_paid_image_and_stops(game, money):
    generator = Paid(during=lambda seed: money.path.write_text("garbage", encoding="utf-8"))
    with pytest.raises(artgen_spend.SpendError, match="spend ledger"):
        run(game, money, generator, count=3)
    assert generator.seeds == [10] and (game.parent / "o" / "rook_10.png").is_file()


def test_extras_that_do_not_fit_are_not_made_and_the_run_ends_ok_saying_why(game, money):
    money.limits(per_run=0.1)
    events = []
    generator = PaidAlwaysCut()
    results = run(game, money, generator, count=1, extra=5, events=events)
    assert [r.extra for r in results] == [False, True, True] and generator.seeds == [10, 11, 12]
    estimate, budget, spent = money_events(events)
    assert (estimate["maxExtra"], estimate["total"]) == (5, 0.24)
    assert budget["kind"] == "budget" and "the run's limit is $0.1000" in budget["reason"]
    assert spent["amount"] == 0.09 == money.spent()


def test_a_base_image_that_no_longer_fits_fails_the_run_and_keeps_what_was_made(game, money):
    events = []
    generator = Paid(during=lambda seed: money.spend(1.95))  # another process, meanwhile
    with pytest.raises(artgen_spend.OverBudget, match="the day's limit"):
        run(game, money, generator, count=3, events=events)
    assert generator.seeds == [10] and (game.parent / "o" / "rook_10.artgen.json").is_file()
    assert events[-1] == {"kind": "spent", "currency": "USD", "amount": 0.03}
    assert money.spent() == pytest.approx(1.98)


@pytest.mark.parametrize("error, charged", [
    (GenerationError("refused: HTTP 400", billed=False), 0.0),
    (GenerationError("no answer after the request was sent"), 0.04),
    (GenerationError("blocked", cost=Cost(0.001)), 0.001),
    (TimeoutError("slow"), 0.04),
    (RuntimeError("a bug of ours"), 0.04),
    (KeyboardInterrupt(), 0.04),
    (Cancelled(), 0.04),
])
def test_a_failed_call_is_released_or_charged_by_what_is_known_of_it(game, money, error, charged):
    def fail(seed):
        raise error

    events = []
    with pytest.raises(type(error)):
        run(game, money, Paid(during=fail), count=2, events=events)
    assert money.spent() == charged
    assert events[-1] == {"kind": "spent", "currency": "USD", "amount": charged}


def test_a_cancel_during_a_paid_call_writes_its_image_and_stops_before_the_next(game, money):
    cancel = threading.Event()
    generator = Paid(during=lambda seed: cancel.set())
    for count in (3, 1):  # the last call of a run too
        cancel.clear()
        out = game.parent / f"o{count}"
        with pytest.raises(Cancelled):
            run(game, money, generator, count=count, out=out, cancel=cancel)
        assert sorted(p.name for p in out.iterdir()) == ["rook_10.artgen.json", "rook_10.png"]
    assert generator.seeds == [10, 10] and money.spent() == 0.06


def test_a_cancel_before_the_first_paid_call_calls_nothing(game, money):
    cancel = threading.Event()
    cancel.set()
    generator = Paid()
    with pytest.raises(Cancelled):
        run(game, money, generator, cancel=cancel)
    assert generator.seeds == [] and money.spent() == 0


def test_two_ledgers_on_one_file_cannot_overshoot_together(money):
    limits = artgen_spend.Limits(per_run=100.0, per_day=1.0)
    taken, refused = [], []

    def spend():
        budget = artgen_spend.Budget(money.ledger(), limits, 0.05)
        for _ in range(8):
            try:
                taken.append(budget.reserve())
            except artgen_spend.OverBudget:
                refused.append(1)

    threads = [threading.Thread(target=spend) for _ in range(6)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    assert (len(taken), len(refused)) == (20, 28) and money.spent() == 1.0
    assert [p.name for p in money.path.parent.iterdir()] == ["spend.json"]


def age(path, seconds):
    then = time.time() - seconds
    os.utime(path, (then, then))


def test_a_stale_lock_is_taken_over(money):
    ledger = money.ledger(wait_s=5.0, stale_s=60.0)
    money.path.parent.mkdir()
    ledger.lock_path.write_text("a process that died", encoding="utf-8")
    age(ledger.lock_path, 120)
    guard = ledger.lock_path.with_name(ledger.lock_path.name + artgen_spend.TAKEOVER_SUFFIX)
    guard.write_text("", encoding="utf-8")  # it died while taking one over, too
    age(guard, 120)
    with ledger.change() as days:
        days[DAY] = 5
    assert ledger.spent() == 5 and [p.name for p in money.path.parent.iterdir()] == ["spend.json"]


def test_a_lock_that_is_held_refuses_after_the_wait_and_stays(money):
    ledger = money.ledger(wait_s=0.1, stale_s=60.0)
    money.path.parent.mkdir()
    ledger.lock_path.write_text("another run", encoding="utf-8")
    with pytest.raises(artgen_spend.SpendError, match="stays locked"):
        with ledger.change():
            pytest.fail("the lock is another's")
    assert ledger.lock_path.read_text(encoding="utf-8") == "another run" and not money.path.exists()


def test_a_holder_whose_lock_was_taken_over_writes_nothing(money):
    ledger = money.ledger()
    with pytest.raises(artgen_spend.SpendError, match="taken over"):
        with ledger.change() as days:
            days[DAY] = 5
            ledger.lock_path.write_text("the one who took it", encoding="utf-8")
    assert not money.path.exists() and ledger.lock_path.read_text(encoding="utf-8") == "the one who took it"


def cli(game, monkeypatch, generator, *flags):
    monkeypatch.setattr(artgen_providers, "make_providers", lambda kind, url: artgen_providers.Providers([generator]))
    return artgen.main(["generate", "--app-root", str(game), "--preset", "wood", "--subject", "rook", "--seed", "10",
                        "--out", str(game.parent / "o"), *flags])


def test_cli_says_the_price_and_what_was_spent(game, money, monkeypatch, capsys):
    assert cli(game, monkeypatch, Paid(), "--count", "2") == artgen.EXIT_OK
    lines = capsys.readouterr().out.splitlines()
    assert lines[0] == "price: up to $0.0400 per file, 2 asked: up to $0.0800" and lines[-1] == "spent: $0.0600"
    assert cli(game, monkeypatch, Paid(), "--count", "1", "--json") == artgen.EXIT_OK
    events = [json.loads(line) for line in capsys.readouterr().out.splitlines()]
    assert events[0]["kind"] == "estimate" and [e["amount"] for e in events if e["kind"] == "spent"] == [0.03]
    assert cli(game, monkeypatch, Paid(), "--count", "2", "--max-cost", "0.01") == artgen.EXIT_FAILED
    assert "the run's limit is $0.0100" in capsys.readouterr().err


@pytest.fixture(params=[signal.default_int_handler, signal.SIG_IGN], ids=["terminal", "background_job"])
def sigint(request):
    """What SIGINT is when a run starts; a shell's `&` job has it ignored."""
    previous = signal.signal(signal.SIGINT, request.param)
    yield request.param
    signal.signal(signal.SIGINT, previous)


def test_cli_ctrl_c_during_a_paid_call_keeps_its_image_and_ends_cancelled(game, money, monkeypatch, capsys, sigint):
    generator = Paid(during=lambda seed: signal.raise_signal(signal.SIGINT))
    assert cli(game, monkeypatch, generator, "--count", "3") == artgen.EXIT_CANCELLED
    assert generator.seeds == [10] and (game.parent / "o" / "rook_10.png").is_file() and money.spent() == 0.03
    out = capsys.readouterr()
    assert "spent: $0.0300" in out.out and "after the paid call in flight" in out.err
    assert signal.getsignal(signal.SIGINT) is sigint


def test_cli_a_second_ctrl_c_abandons_the_call_at_the_estimate(game, money, monkeypatch, capsys, sigint):
    past_the_second = []

    def twice(seed):
        signal.raise_signal(signal.SIGINT)
        # two presses with no handler run between them would merge into one
        assert signal.getsignal(signal.SIGINT) is signal.default_int_handler
        signal.raise_signal(signal.SIGINT)
        past_the_second.append(seed)

    assert cli(game, monkeypatch, Paid(during=twice), "--count", "3") == artgen.EXIT_CANCELLED
    assert not past_the_second and money.spent() == 0.04 and signal.getsignal(signal.SIGINT) is sigint


def test_cli_a_second_ctrl_c_after_the_answer_settles_the_real_cost(game, money, monkeypatch, capsys, sigint):
    provenance_of = artgen_service.provenance_of

    def interrupted(*args, **keys):
        signal.raise_signal(signal.SIGINT)
        return provenance_of(*args, **keys)

    monkeypatch.setattr(artgen_service, "provenance_of", interrupted)
    generator = Paid(during=lambda seed: signal.raise_signal(signal.SIGINT))
    assert cli(game, monkeypatch, generator, "--count", "3") == artgen.EXIT_CANCELLED
    assert money.spent() == 0.03 and signal.getsignal(signal.SIGINT) is sigint
    assert (game.parent / "o" / "rook_10.png").is_file() and not (game.parent / "o" / "rook_10.artgen.json").exists()


def test_the_poll_prices_a_paid_provider_and_the_bridge_logs_and_limits_its_runs(game, money):
    editor = FakeEditor(game)
    lines = []
    bridge = artgen_bridge.Bridge(editor, Paid(), log=lines.append, ledger=money.ledger())
    money.spend(0.5)
    bridge.tick()
    for row in editor.polls[-1]["providers"]:  # the one paid fake stands for every provider
        assert row["price"] == {"perImage": 0.04} and row["spend"] == {"today": 0.5, "perRun": 0.5, "perDay": 2.0}
    editor.request("wood", "knight", count=2, maxCost=0.05)
    run_until(bridge, editor, lambda: editor.run["state"] not in ("Queued", "Running"))
    assert editor.run["state"] == "Failed" and "the run's limit is $0.0500" in editor.run["error"]
    editor.request("wood", "knight", count=1)
    run_until(bridge, editor, lambda: editor.run["state"] not in ("Queued", "Running"))
    assert editor.run["state"] == "Done", editor.run["error"]
    assert f"request {editor.run['id']}: price: up to $0.0400 per file, 1 asked: up to $0.0400" in lines
    assert f"request {editor.run['id']}: spent: $0.0300" in lines
    money.path.write_text("garbage", encoding="utf-8")
    bridge._status_at = None
    bridge.tick()
    assert list(editor.polls[-1]["providers"][0]["spend"]) == ["error"]


def test_the_poll_of_a_free_provider_has_no_price(game, money):
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, FakeGenerator(), log=lambda *a: None)
    bridge.tick()
    assert all("price" not in row and "spend" not in row for row in editor.polls[-1]["providers"])


def methods_of(editor):
    return [method for method, _ in editor.calls if method != "artgen_poll"]


def test_the_bridge_reports_the_money_of_a_run_in_order_and_reads_the_spend_again_at_its_end(game, money):
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, PaidAlwaysCut(), clock=lambda: 0.0, log=lambda *a: None, ledger=money.ledger())
    bridge.tick()
    editor.request("wood", "knight", count=1, extra=2, maxCost=0.05)
    run_until(bridge, editor, lambda: editor.run["state"] not in ("Queued", "Running"))
    assert editor.run["state"] == "Done", editor.run["error"]
    estimate, budget, spent = [params for method, params in editor.calls if method == "artgen_spend_report"]
    run_id = editor.run["id"]
    assert estimate == {"id": run_id, "event": "estimate", "currency": "USD", "perImage": 0.04, "count": 1, "maxExtra": 2,
                        "total": 0.12}
    assert (budget["id"], budget["event"]) == (run_id, "budget") and "the run's limit is $0.0500" in budget["reason"]
    assert spent == {"id": run_id, "event": "spent", "currency": "USD", "amount": 0.03}
    assert methods_of(editor)[0] == "artgen_spend_report", "the price is told before the first file"
    assert methods_of(editor)[-3:] == ["artgen_spend_report", "artgen_spend_report", "artgen_done"]
    bridge.tick()  # the clock stands still: only the end of a run that spent makes the statuses be read
    assert editor.polls[-1]["providers"][0]["spend"]["today"] == 0.03


class OlderEditor(FakeEditor):
    """An editor without `artgen_spend_report`."""

    def call(self, method, params=None):
        if method == "artgen_spend_report":
            raise ControlError("unknown_method", method)
        return super().call(method, params)


def test_a_spend_report_the_editor_refuses_is_logged_and_the_run_goes_on(game, money):
    editor = OlderEditor(game)
    lines = []
    bridge = artgen_bridge.Bridge(editor, Paid(), log=lines.append, ledger=money.ledger())
    bridge.tick()
    editor.request("wood", "knight", count=1)
    run_until(bridge, editor, lambda: editor.run["state"] not in ("Queued", "Running"))
    assert editor.run["state"] == "Done", editor.run["error"]
    assert len(editor.run["variants"]) == 1 and not bridge.busy
    assert sum("the editor took no report" in line for line in lines) == 2, "the estimate and what was spent"


def test_a_free_run_sends_no_money_report(game, money):
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, FakeGenerator(), log=lambda *a: None, ledger=money.ledger())
    bridge.tick()
    editor.request("wood", "knight", count=1, maxCost=0)
    run_until(bridge, editor, lambda: editor.run["state"] not in ("Queued", "Running"))
    assert editor.run["state"] == "Done", editor.run["error"]
    assert "artgen_spend_report" not in methods_of(editor)


def test_a_paid_call_is_never_made_again_by_on_error(game, money):
    def fail(seed):
        raise GenerationError("boom")

    generator, asked = Paid(during=fail), []
    request = artgen_service.Request(preset_of(game), "rook", 1, 10, game.parent / "o")
    with pytest.raises(GenerationError, match="boom"):
        artgen_service.generate(request, generator, ledger=money.ledger(), on_error=lambda *args: asked.append(args) or True)
    assert asked == [] and generator.seeds == [10]
    assert money.spent() == pytest.approx(0.04)
