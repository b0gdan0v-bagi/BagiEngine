"""
What a paid provider may spend (tools/artgen/gemini/CLAUDE.md, "Spend"): the limit of a run and of a day, and the ledger of the days
that every checkout of the machine shares. Money is counted in whole millionths of a USD, so that sums meet a limit exactly.
"""

import contextlib
import json
import math
import os
import time
import uuid
from dataclasses import dataclass
from datetime import date
from pathlib import Path

import comfyui_check
from artgen_generators import Cost, RequestError

CURRENCY = "USD"
MICROS = 1_000_000
MAX_USD = 1e9  # what an amount may be at most: anything above is a mistake, and infinity would be no limit

# The keys of tools/artgen/local.json
RUN_LIMIT_KEY = "spendLimitPerRun"
DAY_LIMIT_KEY = "spendLimitPerDay"
DEFAULT_RUN_LIMIT = 0.50
DEFAULT_DAY_LIMIT = 2.00

# In the home folder: a limit of a day that each checkout counted for itself would be no limit
LEDGER_FILE = Path.home() / ".bagi-artgen" / "spend.json"
LEDGER_FORMAT = 1
FORMAT_KEY = "format"
DAYS_KEY = "spentMicroUsd"
LOCK_SUFFIX = ".lock"
TAKEOVER_SUFFIX = ".takeover"
# A lock is held for one read and one write; one older than LOCK_STALE_S was left by a process that died with it. The wait is
# longer, so a run that meets such a lock gets past it
LOCK_STALE_S = 10.0
LOCK_WAIT_S = 15.0
RETRY_S = 0.02
# Windows refuses to replace or remove a file that another program has open for a moment
WINDOWS_TRIES = 50

ESTIMATE_EVENT = "estimate"
BUDGET_EVENT = "budget"
SPENT_EVENT = "spent"
MONEY_EVENTS = (ESTIMATE_EVENT, BUDGET_EVENT, SPENT_EVENT)


class SpendError(RequestError):
    """A paid run that may not spend: a bad limit, or a ledger that cannot be read or written."""


class OverBudget(SpendError):
    """What is asked does not fit the limit of the run or of the day."""


def is_amount(value):
    return type(value) in (int, float) and 0 <= value <= MAX_USD


def _micros(usd, rounding):
    # the inner round drops the noise of binary floats, so 0.1 USD is 100000 and not one more
    return rounding(round(usd * MICROS, 3))


def _usd(micros):
    return micros / MICROS


def _money(micros):
    return f"${_usd(micros):.4f}"


@dataclass(frozen=True)
class Limits:
    per_run: float  # USD
    per_day: float


def load_limits(settings_path=None):
    """The limits of local.json, each with its default. A file or a value that cannot be understood refuses: a limit the user wrote
    is never replaced by a default."""
    path = Path(settings_path or comfyui_check.LOCAL_SETTINGS)
    try:
        settings = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        settings = {}
    except (OSError, ValueError) as error:
        raise SpendError(f"cannot read the spend limits of {path}: {error}") from error
    if not isinstance(settings, dict):
        raise SpendError(f"cannot read the spend limits of {path}: it is not an object")
    values = []
    for key, default in ((RUN_LIMIT_KEY, DEFAULT_RUN_LIMIT), (DAY_LIMIT_KEY, DEFAULT_DAY_LIMIT)):
        value = settings.get(key, default)
        if not is_amount(value):
            raise SpendError(f"{path}: \"{key}\" must be a number of USD, 0 or more, not {value!r}")
        values.append(value)
    return Limits(*values)


def _create(path, token):
    """True when this call made the file `path`, which then holds `token`."""
    try:
        descriptor = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
    except FileExistsError:
        return False
    except PermissionError:
        if os.name != "nt":
            raise
        return False  # Windows says this of a file that another process is just removing
    with os.fdopen(descriptor, "w", encoding="utf-8") as file:
        file.write(token)
    return True


def _is_stale(path, stale_s):
    try:
        return time.time() - path.stat().st_mtime > stale_s
    except FileNotFoundError:
        return False


def _retried(action):
    for _ in range(WINDOWS_TRIES - 1):
        try:
            return action()
        except PermissionError:
            time.sleep(RETRY_S)
    return action()


def _remove(path):
    _retried(lambda: path.unlink(missing_ok=True))


class Ledger:
    """What was spent on each day: one JSON file, changed only under its lock file and replaced whole. A missing file is nothing
    spent; one that cannot be read or written raises SpendError, and never counts as nothing."""

    def __init__(self, path=None, today=None, wait_s=LOCK_WAIT_S, stale_s=LOCK_STALE_S):
        self.path = Path(path or LEDGER_FILE)
        self.lock_path = self.path.with_name(self.path.name + LOCK_SUFFIX)
        self.today = today or (lambda: date.today().isoformat())  # the local date
        self.wait_s = wait_s
        self.stale_s = stale_s

    def spent(self):
        """Millionths of a USD spent today. Takes no lock: the file is only ever replaced whole."""
        return self._read().get(self.today(), 0)

    @contextlib.contextmanager
    def change(self):
        """{date: millionths of a USD} under the lock, written back when the block ends without an exception."""
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            with self._locked() as token:
                days = self._read()
                yield days
                if not self._holds(token):
                    raise SpendError(f"the lock of the spend ledger {self.path} was taken over while it was held")
                self._write(days)
        except OSError as error:
            raise SpendError(f"cannot write the spend ledger {self.path}: {error}") from error

    def _read(self):
        try:
            data = json.loads(self.path.read_text(encoding="utf-8"))
        except FileNotFoundError:
            return {}
        except (OSError, ValueError) as error:
            raise SpendError(f"cannot read the spend ledger {self.path}: {error}") from error
        days = data.get(DAYS_KEY) if isinstance(data, dict) and data.get(FORMAT_KEY) == LEDGER_FORMAT else None
        if not isinstance(days, dict) or not all(type(value) is int and value >= 0 for value in days.values()):
            raise SpendError(f"the spend ledger {self.path} is damaged: repair it, or remove it to start counting from nothing")
        return days

    def _write(self, days):
        temporary = self.path.with_name(f"{self.path.name}.{uuid.uuid4().hex}.tmp")
        try:
            with open(temporary, "w", encoding="utf-8") as file:
                json.dump({FORMAT_KEY: LEDGER_FORMAT, DAYS_KEY: days}, file, indent=2)
                file.flush()
                os.fsync(file.fileno())
            _retried(lambda: os.replace(temporary, self.path))
        finally:
            temporary.unlink(missing_ok=True)

    @contextlib.contextmanager
    def _locked(self):
        token = uuid.uuid4().hex
        deadline = time.monotonic() + self.wait_s
        while not _create(self.lock_path, token):
            if _is_stale(self.lock_path, self.stale_s):
                self._take_over()
            if time.monotonic() >= deadline:
                raise SpendError(f"the spend ledger {self.path} stays locked: remove {self.lock_path} when no run is at work")
            time.sleep(RETRY_S)
        try:
            yield token
        finally:
            if self._holds(token):
                _remove(self.lock_path)

    def _holds(self, token):
        try:
            return self.lock_path.read_text(encoding="utf-8") == token
        except OSError:
            return False

    def _take_over(self):
        """Removes a stale lock. Only the holder of a second lock may, and it looks again: of two processes that saw the same stale
        lock, the later one would otherwise remove the lock the first has made since."""
        guard = self.lock_path.with_name(self.lock_path.name + TAKEOVER_SUFFIX)
        if not _create(guard, ""):
            if _is_stale(guard, self.stale_s):
                _remove(guard)
            return
        try:
            if _is_stale(self.lock_path, self.stale_s):
                _remove(self.lock_path)
        finally:
            _remove(guard)


class Budget:
    """What one paid run may spend: its own limit and the day's, over the ledger. Every call is reserved at its estimate before it
    is made (`reserve`) and settled afterwards (`settle`, `fail`), so runs side by side cannot pass the day's limit together, and a
    process that dies leaves the estimate charged."""

    def __init__(self, ledger, limits, estimate, max_cost=None):
        """`estimate`: the most one call can cost, in USD. `max_cost` can only lower the run's limit."""
        if not is_amount(estimate):
            raise SpendError(f"the provider's estimate {estimate!r} is not an amount")
        self.ledger = ledger
        self.estimate = _micros(estimate, math.ceil)
        self.run_limit = _micros(limits.per_run if max_cost is None else min(limits.per_run, max_cost), math.floor)
        self.day_limit = _micros(limits.per_day, math.floor)
        self.run = 0  # millionths of a USD this run has spent or holds reserved

    def _fit(self, count, today):
        needed = count * self.estimate
        asked = f"{count} file{'' if count == 1 else 's'} at up to {_money(self.estimate)} each ({_money(needed)}) cannot be paid"
        if self.run + needed > self.run_limit:
            raise OverBudget(f"{asked}: the run's limit is {_money(self.run_limit)} ({RUN_LIMIT_KEY}, or the lower max cost asked), "
                             f"{_money(self.run)} spent by this run, {_money(today)} today")
        if today + needed > self.day_limit:
            raise OverBudget(f"{asked}: the day's limit is {_money(self.day_limit)} ({DAY_LIMIT_KEY}), {_money(today)} spent today")

    def check(self, count):
        """Refuses `count` calls that do not fit what is left, and a ledger that cannot be written, before anything is made."""
        with self.ledger.change() as days:
            self._fit(count, days.get(self.ledger.today(), 0))

    def reserve(self):
        """Takes the estimate of one call from both limits and returns the reservation that `settle` or `fail` closes."""
        with self.ledger.change() as days:
            day = self.ledger.today()
            self._fit(1, days.get(day, 0))
            days[day] = days.get(day, 0) + self.estimate
        self.run += self.estimate
        return day

    def charged(self, cost):
        """What a call that gave its output is charged: what the provider says, else the estimate."""
        if cost is not None and is_amount(cost.amount):
            return cost
        return Cost(_usd(self.estimate), cost.usage if cost is not None else {}, estimated=True)

    def settle(self, reservation, cost):
        """Replaces a reservation by what the call did cost."""
        change = _micros(self.charged(cost).amount, math.ceil) - self.estimate
        if not change:
            return
        self.run += change
        with self.ledger.change() as days:
            days[reservation] = max(0, days.get(reservation, 0) + change)

    def fail(self, reservation, error):
        """Closes the reservation of a call that raised: released when the error says nothing was billed, settled at the cost it
        names, else (an unknown outcome) the estimate stays charged."""
        cost = getattr(error, "cost", None)
        if cost is None:
            if getattr(error, "billed", True):
                return
            cost = Cost(0.0)
        with contextlib.suppress(SpendError):  # the estimate stays charged, and the call's own error is the one to tell
            self.settle(reservation, cost)

    def estimate_event(self, count, extra):
        return {"kind": ESTIMATE_EVENT, "currency": CURRENCY, "perImage": _usd(self.estimate), "count": count, "maxExtra": extra,
                "total": _usd((count + extra) * self.estimate)}

    def spent_event(self):
        return {"kind": SPENT_EVENT, "currency": CURRENCY, "amount": _usd(self.run)}


def cost_record(cost):
    """The `cost` of a provenance record."""
    return {"currency": CURRENCY, "amount": round(cost.amount, 6), "estimated": cost.estimated, "usage": cost.usage}


def spend_status(ledger):
    """{today, perRun, perDay} in USD, as the poll tells it; {error} when the limits or the ledger cannot be read."""
    try:
        limits = load_limits()
        return {"today": _usd(ledger.spent()), "perRun": limits.per_run, "perDay": limits.per_day}
    except SpendError as error:
        return {"error": str(error)}


def describe(event):
    """The line the command line and the bridge's log say for a money event of a run; None for any other event."""
    if event["kind"] == ESTIMATE_EVENT:
        extra = f" and at most {event['maxExtra']} extra" if event["maxExtra"] else ""
        return f"price: up to ${event['perImage']:.4f} per file, {event['count']} asked{extra}: up to ${event['total']:.4f}"
    if event["kind"] == BUDGET_EVENT:
        return f"no extra file: {event['reason']}"
    if event["kind"] == SPENT_EVENT:
        return f"spent: ${event['amount']:.4f}"
    return None
