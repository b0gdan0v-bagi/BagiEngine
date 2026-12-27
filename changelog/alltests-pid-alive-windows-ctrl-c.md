# alltests on Windows: asking whether a run is alive sends no Ctrl+C

- Version: 1.81.1
- Entry: alltests-pid-alive-windows-ctrl-c
- Date: 2026-12-26
- Bump: patch

## Changed
- `tools/alltests/alltests.py` asks Windows for the state of the process that holds the lock. Before, the question was a Ctrl+C to the programs of the console, and a run that had ended could be an error instead of an answer.
