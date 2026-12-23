# tools/telemetry

Reads what the `Telemetry` of apps sent to their receiver (the three reading calls: `src/Modules/BECore/Telemetry/RECEIVER.md`). Standard library only, Python 3.10+, macOS, Linux and Windows. Tests: `python3 -m unittest discover -s tools/telemetry/tests` against a fake receiver on the loopback, ctest `BagiTelemetryTool`; no test reaches a real server. The fixtures of the report name the members of the engine's records as the engine writes them (gtest `TelemetryReaderFixtureTest`): a renamed member changes the fixtures and the tool.

| Command | What |
|---------|------|
| `telemetry.py download [--url U] [--mirror DIR]` | makes the mirror hold what the receiver lists |
| `telemetry.py report [--url U] [--mirror DIR]` | writes `<mirror>/report/` from the mirror; no token, no request |
| `telemetry.py pull [--url U] [--mirror DIR]` | both |
| `telemetry.py keep-symbols BINARY --target NAME` | puts what the binary's stacks are read by into the store ("Symbols") |

Exit 0: done. 1: the receiver could not be read whole (`pull` still reports what it has), or a binary gave no symbols to keep. 2: a setting is missing or unusable.

## Settings

| Variable | Meaning |
|----------|---------|
| `BAGI_TELEMETRY_READ_URL` | the receiver's address, when `--url` is not given: `https`, or `http` to the loopback |
| `BAGI_TELEMETRY_COLLECT_TOKEN` | the collect token; never an argument and never printed |

Both are read from the environment, else from `.env` of the current folder. A redirect is an error: following it would hand the token on.

## The mirror

**Downloaded data is untrusted and personal** (players' words, logs, pictures): it stays outside git, and the tool refuses a mirror inside a repository.

`~/.bagi/telemetry/mirror/<name from the address>/`, or `--mirror`:

| Path | What |
|------|------|
| `.bagi-telemetry-mirror` | the address the folder mirrors. A folder that has files but not this one, or mirrors another address, is refused: nothing is removed anywhere else |
| `streams/<stream>/<index>.jsonl`, `.bin`, `.json` | a piece, by its exact `Content-Type`; fetched once |
| `report/` | what was made of the pieces; removed whenever a piece is |

**The mirror follows the receiver:** what is no longer listed (the retention, a deletion request) is removed, so the retention and a deletion hold for the copy too. Only a listing that was read whole and has no damaged entry removes anything. A copy made of the mirror by hand is nobody's to clean.

## The report

`report/report.md`, and `report/feedback/<stream>-<index>/` with `feedback.md` and the files of each feedback. Rebuilt whole on every run. A damaged piece or line is counted and left out; deletion requests are skipped. No install id is written.

A **build** is `app`, `appVersion`, `engine`, `platform` of a piece's start line. A **run** is a stream.

| Column | What |
|--------|------|
| sessions | runs with a `TelemetrySessionStarted` |
| installs | distinct install ids of those runs |
| crashed | runs that a `TelemetryCrash` names, a failed assertion included. The record counts for the failed run's build as it gives it, not for the build of the run that sent it; one that names no run (a page that failed before it opened the channel) is counted under the table |
| crash-free | the share of the runs that did not crash, among the sessions and the crashed runs together: a run that failed early may have sent no session record |
| foreground s, p95 frame ms | the median over the runs, each by its latest `TelemetrySessionSummary` |
| load s | the median of `TelemetrySessionLoaded` |
| feedback | `TelemetryFeedback` records |
| lost records | the sum over the runs of the largest `dropped` of their start lines |

**App events** are all other records, counted by name per build. **A feedback's files** are found by the stream and the index its record gives, and only `screenshot.png` and `state.json` are taken.

## Symbols

A build that sends telemetry leaves what its crash stacks are read by on **the machine that built it**: `BAGI_TELEMETRY_SYMBOLS`, else `~/.bagi/telemetry/symbols`. Nothing is committed or uploaded, no tool removes an entry (delete the folders by hand), and a crash of a build made on another PC reads only there.

| Entry | Holds | Made by |
|-------|-------|---------|
| `<build id>/`, as the record's `image` writes it | the executable, its `.dSYM` or `.pdb` when one lies beside it, `build.json` | the `POST_BUILD` step of a desktop target with a receiver's address |
| `web-<App>-engine-<sha>[-game-<sha>]/` | `<App>.html.symbols`, `build.json` with the full commits | `tools/web/package.py --commit` |

A desktop entry is kept once; a page's is replaced by the next package of the same commits, which is the one that gets served.
