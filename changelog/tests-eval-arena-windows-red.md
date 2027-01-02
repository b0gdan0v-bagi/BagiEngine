# The agent eval runs on Windows

- Version: 1.134.2
- Entry: tests-eval-arena-windows-red
- Date: 2027-01-02
- Bump: patch

## Changed
- `tools/control/eval/eval_runner.py` writes the scratch folder of a scenario (`{tmp}`), `--project=` and the overlay flag with `/` on every OS, so a scenario that names a path works on Windows too. The tests of the agent eval and of the arena pass on Windows.
