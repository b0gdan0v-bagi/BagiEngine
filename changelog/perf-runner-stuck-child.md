# perf.py waits forever for a benchmark stuck in the kernel and loses the whole run on one failed benchmark

- Version: 0.45.19
- Entry: perf-runner-stuck-child
- Date: 2026-12-10
- Bump: patch

## Changed
- `tools/perf/perf.py` runs each benchmark in a process group of its own and kills the group on timeout or Ctrl+C with a bounded wait; a child stuck in kernel sleep is named in the reason and left behind instead of hanging the run. A failed or timed-out benchmark is now that benchmark's failure (`FAILED` in the report, a `failed` map in `--json`) while the others keep their results; the run still exits 1 and writes nothing to the baseline (`tools/perf/CLAUDE.md`). Adapt: a game's tool that reads `perf.py --json` may read the new `failed` map.
