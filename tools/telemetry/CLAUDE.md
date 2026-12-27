# tools/telemetry

Reads what the `Telemetry` of apps sent to their receiver (the three reading calls: `src/Modules/BECore/Telemetry/RECEIVER.md`). Standard library only, Python 3.10+, macOS, Linux and Windows. Tests: `python3 -m unittest discover -s tools/telemetry/tests` against a fake receiver on the loopback, ctest `BagiTelemetryTool`; no test reaches a real server. The fixtures of the report name the members of the engine's records as the engine writes them (gtest `TelemetryReaderFixtureTest`): a renamed member changes the fixtures and the tool.

| Command | What |
|---------|------|
| `telemetry.py download [--url U] [--mirror DIR]` | makes the mirror hold what the receiver lists |
| `telemetry.py report [--url U] [--mirror DIR]` | writes `<mirror>/report/` from the mirror; no token, no request |
| `telemetry.py pull [--url U] [--mirror DIR]` | both; the report is written also when the download failed |
| `telemetry.py file-crashes --area A [--dry-run] [--limit N] [--url U] [--mirror DIR]` | files a todo entry for each new crash group of the mirror ("Crash groups") |
| `telemetry.py keep-symbols BINARY --target NAME` | puts what the binary's stacks are read by into the store ("Symbols") |

Exit 0: done. 1: the receiver could not be read whole (`pull` still reports what the mirror holds), a binary gave no symbols to keep, or the todo store refused. 2: a setting is missing or unusable.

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
| `streams/<stream>/<index>.jsonl`, `.bin`, `.json` | a piece, by its exact `Content-Type`; fetched once, one that failed by a later run; several failed requests in a row end a download |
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

**Reading:** `report` and `file-crashes` name the frames from this store: a page's by its symbol map (two targets of the same commits: `--symbols-app`), a desktop's bare or unnamed addresses of the app's image by `llvm-symbolizer` (`LLVM_SYMBOLIZER`, `PATH`, the usual LLVM folders). `c++filt`, when there, only shows names demangled.

## Crash groups

One group is one `TelemetryCrash` key, the part that stays from build to build:

| Crash | Key, after the app and the kind |
|-------|--------------------------------|
| `signal`, `exception`, a page's `error`, `rejection`, `abort` | the signal or code (a page's: the name of the error) and the first five named frames after the handler's, the raise's and the abort's own: names alone, no address, offset or line. A page's wasm frames alone: its script is minified, so without any such frame the message with numbers replaced is keyed instead |
| `assert`, `fatal` | the source file and the expression (without one, the message with numbers replaced), not the line |
| no stack (Android) | the reason with numbers replaced, and the platform |

The `SIGTRAP` or breakpoint exception a failed assertion ends in is counted with that assertion. **A group whose frames of the app have no names is reported with what is missing and never filed:** bare addresses differ in every build and would give an entry each.

`file-crashes` files `crash-<app>-<10 hex of the key>` through `tools/todo/todo.py --actor telemetry`. A group counts as filed while an entry of its id exists, whatever its status, so a crash that returns after its fix shows in the report alone. The entry is **`deferred`**: its text comes from whoever holds a build's write key, so no loop takes it before the owner has looked. An entry the store refuses to add (one the token may not see) is said at the end, exit 1, and the others are filed. It holds the kind, reason, stack, builds, counts and dates in a block marked as a client's data, and never log lines, feedback text, install or stream ids.

## An app that already keeps match logs

For an app that posts match logs to its own store (`/matches/`, `tools/web/CLAUDE.md`, "Match logs"; Mahjong does): what a hand, a level and a hint say become declared events (`docs/guide/telemetry.md`, "Your own events"), and a whole match log that has to stay goes as an attachment that a record names. That puts it under the consent and the retention of the channel, and it reaches a desktop and a phone too. The match store can stay until the app has moved.
