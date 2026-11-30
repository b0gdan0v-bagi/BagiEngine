# The Gemini provider and paid providers

## Spend

Any paid provider (a session whose `estimate()` is not `None`) runs under `artgen_spend.py`, so it cannot spend past the limit of a run or of a day. A free one (ComfyUI, the plain fake) is not touched: no limit is read, no ledger, no `cost`.

**What a provider owes** (`artgen_generators.py`):

- `Session.estimate()`: the **most** one `run()` can cost, in USD. The limits hold only as far as it is an upper bound. `Generator.price()`: the same for the default settings, without a network (the poll asks it).
- `Output.cost` (`amount`, `usage`, `estimated`). Without one, or with an amount that is not a number, the estimate is charged, `estimated: true`.
- A failed `run()` is charged at the estimate unless its `GenerationError` says otherwise: `billed=False` for a call that cannot have been billed (never sent, a refused connection, an HTTP refusal), `cost` when the answer said what it cost. A timeout or a broken answer after sending stays billed, and so does any other exception: an unknown outcome must not read as free.
- A paid `run()` gets no `cancel`, and nothing retries it: each call may be billed. A cancel takes effect after the file of the call in flight is written, before the next call. On the command line the first Ctrl+C of a paid run is such a cancel, the second abandons the call.

**Limits.** `spendLimitPerRun` and `spendLimitPerDay` (USD) of the git-ignored `tools/artgen/local.json`, defaults in `artgen_spend.py`. A request's `max_cost` (`--max-cost`, the bridge's `maxCost`) can only lower the run's limit. A file or value that cannot be understood refuses paid runs rather than falling back to a default.

**The ledger** `~/.bagi-artgen/spend.json` holds what was spent per local date, shared by every checkout of the machine. It changes only under `spend.json.lock` (`O_EXCL`; a stale one is taken over) and is replaced atomically. A missing file is nothing spent; one that cannot be read or written refuses paid runs and never counts as zero (a person repairs or removes it).

**A run.** After the status check and before anything is written or sent, `count` times the estimate must fit what is left of both limits. Each call then reserves its estimate under the lock and settles at the actual cost afterwards, so runs side by side cannot pass the day's limit together, and a process that dies leaves the estimate charged. A `regenerate` extra that no longer fits is not made (the run ends ok with a `budget` event); a base image that no longer fits (another run spent meanwhile) fails the run, keeping what was made.

**What is told.** `estimate` before the first call, `spent` at the end however it ends: the command line prints both (`--json`: as events), the bridge logs them. The provenance of each file gets `cost: {currency, amount, estimated, usage}`; a failed call has no file, so only `spent` and the ledger count it. The poll's `providers[]` row of a paid provider has `price: {perImage}` and `spend: {today, perRun, perDay}` (`{error}` when limits or ledger cannot be read).

Tests point `comfyui_check.LOCAL_SETTINGS` and `artgen_spend.LEDGER_FILE` at temporary files (`tests/test_artgen_spend.py`).
