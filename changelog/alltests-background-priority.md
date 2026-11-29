# alltests: a full run leaves macOS's background band and keeps the Mac awake

- Version: 0.31.19
- Entry: alltests-background-priority
- Date: 2026-11-29
- Bump: patch

## Added
- `tools/alltests/alltests_host.py`: the two steps above, called by every starter of a full run. Adapt: nothing.

## Changed
- `tools/alltests/alltests.py` (macOS): a full run first leaves the background band it inherited (a launchd job of `ProcessType` `Background`, as BagiTodo's agent, kept the build and the tests on the efficiency cores, and test shards hit their timeouts): `setpriority`, `taskpolicy -B -p`, or once a restart of the script through `taskpolicy -a`, same pid; one `alltests:` line says the priority before and after. A call that fails is named and the run goes on. Adapt: nothing.
- A full run, a `--wait` and a dry run keep the Mac from idle sleep until they end (`caffeinate -i -w <pid>`); a closed lid still sleeps. Adapt: nothing.
