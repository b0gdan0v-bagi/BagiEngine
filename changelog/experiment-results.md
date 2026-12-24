# Arena: charts, a CSV and one case run again

- Version: 1.29.0
- Entry: experiment-results
- Date: 2026-12-24
- Bump: minor

## Added
- The report of a sweep draws each metric over one parameter as bars and over two as a shaded table; the task's `charts` chooses them.
- `arena.py export <run>` writes `cases.csv`: a row per case and participant with the parameters, the metrics, the versions and the exact command. A result pack holds the file too.
- `arena.py rerun <run> <case>` plays one case again and compares it with the run.
