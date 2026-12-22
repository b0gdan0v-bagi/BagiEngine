# tools/telemetry

Reads what the `Telemetry` of apps sent to their receiver (the three reading calls: `src/Modules/BECore/Telemetry/RECEIVER.md`). Standard library only, Python 3.10+, macOS, Linux and Windows. Tests: `python3 -m unittest discover -s tools/telemetry/tests` against a fake receiver on the loopback, ctest `BagiTelemetryTool`; no test reaches a real server.

| Command | What |
|---------|------|
| `telemetry.py download [--url U] [--mirror DIR]` | makes the mirror hold what the receiver lists |

Exit 0: done. 1: the receiver could not be read whole. 2: a setting is missing or unusable.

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
