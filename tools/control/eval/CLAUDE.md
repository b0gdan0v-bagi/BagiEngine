# MCP eval

Measures how well a **model agent** uses the editor's own MCP server (`src/Modules/RemoteControl/CLAUDE.md`, "The editor's MCP server"; the tools are `assets/mcp/editor.json`): the same task, a number per scenario, compared with the last baseline, so a change of a tool, a docstring or a guide topic shows as better or worse. Standard library and the control client only. **No model runs in any test and never in a ctest**: a run costs money, so it prints the price first and asks.

| File | Purpose |
|------|---------|
| `mcp_eval.py` | The command line, the price question, the exit codes |
| `eval_scenarios.py` | Scenario format, `load` / `load_all`, `run_setup`, `judge`, `run_solution` |
| `eval_runner.py` | `run_scenario` (editor, `setup`, agent, checks, journal), `validate_scenario`, `EditorSession`, `copy_tracked_files` |
| `eval_agent.py` | `build_command`, `mcp_config`, `agent_environment`, `parse_stream` (the `claude -p` stream) |
| `eval_journal.py` | `read_journal`: the editor's MCP journal as `JournalSummary` |
| `eval_report.py` | `compare` against a record, the report text |
| `eval_baseline.py` | The record, and the baseline plan in the store or a local file |
| `scenarios/<group>.jsonl` | The set: `scenes-ui`, `assets`, `gameplay-play`, `navigation`, `project-config`, `editor-commands` (the command rows and panel fields: add a string key, play speed, open a panel, a check box), `orientation` (the project and the checkout mode below) |
| `tests/` | `fake_editor.py` and `fake_agent.py` are the doubles; `test_scenarios_set.py` needs no executable |

## A scenario

One JSON object per line, UTF-8; an unknown member, a duplicate id, a `group` that is not the file stem or a vacuous check is an `EvalScenarioError` naming file and line.

- `id` (`[a-z0-9-]+`, unique over all files), `group`, `title`, `prompt`: what a person types, never a tool name. `flags`: extra editor flags; `{tmp}` in any string is the scenario's scratch folder, written with `/` on every OS, as are the `--project=` and `--content-overlay=` flags the runner passes (the editor reports paths with `/`).
- `setup`: control calls (`{method, params?}`) that must answer no error; the editor starts with the scene of `BagiStress`, a scenario that needs another builds it here.
- `checks`: control reads judged by `scenario.evaluate` (`result`, `equal`, `pointers`, `error` of `tools/control/CLAUDE.md`, "Scenario files"), never by the agent's words. A question scenario is judged by a state change that proves the answer (rename a node to the answer).
- `project` or `checkout`, with `untouched` (never one without the other, never both folders): the project and the checkout mode, below. `project` is a template id of `bagi_project.template_ids()`, `checkout` the name of an app executable (`BagiDemo`: its editor runs and the agent works in a copy of the engine's tracked files); `untouched` are the files of that folder the agent must leave byte for byte (of the checkout: repository-relative). A file the template or the repository lacks, a path that leaves the folder, an empty list and a duplicate are refused as vacuous.
- `solution`: control calls that make the checks pass with no model; `budget.calls`: what a good run may call (twice the solution, at least 4).
- Every solution call is a tool the editor's MCP serves (a test): the `gameplay-play` group is served since `editor-mcp-command-bridge`, so its baseline is from before and needs a new paid run by the owner, and `editor-commands` has no baseline yet. A scenario that needs what the MCP lacks stays in and fails at the baseline: the umbrella's gaps show by turning to passed.

## The project mode

The default run hides everything of a person's setup: no built-in tool, only the editor's MCP, an empty working folder. A scenario with `project` runs as a person's agent does, to measure whether it orients itself (the task is the open content, not the files): the runner makes the project from the template in the scratch folder (`create_project`, so it holds `AGENTS.md` and `.mcp.json`), starts the editor with `--project=<it>` (so with `BagiPlayer`: `--preset` without `--app` picks it per scenario, "Running"; `ProjectGame` is what the templates' bindings name), and runs the agent in that folder. `eval_agent.build_command(in_project=True)` has no `--mcp-config`, `--strict-mcp-config`, `--tools ""` or `--setting-sources ""`: the server comes from the folder's own `.mcp.json` through `BAGI_MCP_URL` and `BAGI_MCP_TOKEN` in the agent's environment (the person's `BAGI_EDITOR_DIR` stays hidden), `Read` `Edit` `Write` `Bash` are allowed, and the project's and local settings are read, the person's are not. In both folder modes the agent is told what a chat tells it in a project: `build_command(hint=)` puts the content hint into the one `--append-system-prompt`, before `CANNOT_RULE`. `read_content_hint` reads `kEditorContentAgentHint` from `src/Widgets/Terminal/TerminalLaunchers.h` (adjacent string literals up to `;`, refused when it has an escape, a `"` or a non-ASCII character), so the eval never holds a copy of the words. `--content-overlay` stays, so the editor's own saves go to the overlay and any change of a project file is by hand: it is judged after the checks, and a changed or deleted `untouched` file fails the scenario whatever the checks say. `--validate` also fails a solution that changes one. Not proven without a model: that `claude -p` accepts the folder's `.mcp.json` unasked (the first paid run says; the fallback is `--mcp-config` of that file).

**The checkout mode** (`checkout`, the case of a content showcase such as `BagiDemo`, whose chat starts in the engine's checkout): the editor of that app runs with no `--project`, and the agent works in a copy of the repository's tracked files (`git ls-files -z` of `REPOSITORY_ROOT`, regular files and symlinks, in `<scratch>/checkout`), so it sees the checkout's `CLAUDE.md` files and `.claude/settings.json` (its hooks may run in the agent's session) and a hand edit can never damage the real one. The `untouched` bytes are read from the copy and judged there; a listed file the repository does not track is a `RunnerError`, never a vacuous pass. The command, the environment and the hint are the project mode's. `EditorSession(repository=)` is the work tree to copy (tests use a small one).

## Running

```bash
python3 tools/control/eval/mcp_eval.py --preset macos-debug --group assets   # prints "N scenarios x R runs, model M, at most $X ..." and asks y/N
python3 tools/control/eval/mcp_eval.py --preset macos-debug --validate        # no model: checks fail after setup, pass after solution
python3 tools/control/eval/mcp_eval.py --list
```

`--exe PATH` or `--preset P --app G` names one editor build for every scenario; `--preset` alone picks each scenario's own (`BagiStress`, `BagiPlayer` for a `project`, its app for a `checkout`), so `--group orientation` is one run, and a scenario whose build is missing is skipped with the `skip:` line while the others run; `--only ids`, `--model` (`haiku`, `sonnet` on request), `--repeat N` (medians), `--max-budget-usd` (cap per scenario), `--json FILE`, `--keep`, `--scratch DIR` (outside every git work tree: the folders hold the MCP token). `--agent-command` replaces `claude` (placeholders `{prompt}` `{mcp_config}` `{model}` `{url}`; cost not known, nothing asked). No terminal and no `--yes`, or a `no`, is exit 2. Each scenario gets its own headless editor (`--editor --mcp --mcp-port=0 --content-overlay`, own `BAGI_EDITOR_DIR`), stopped after; in the default mode the agent sees that editor's MCP only, with no built-in tool, and not `BAGI_EDITOR_DIR`.

Exit codes: 0 no regression; 3 a regression (a scenario that passed now fails, or fewer passes); 1 a run that could not be carried out (an editor that did not start; `--validate`: a scenario not proven); 2 bad input; 77 skipped (no executable, no `claude`).

## What is measured, and from where

- **The journal** (`<BAGI_EDITOR_DIR>/journal/mcp-*.jsonl`, written by the editor): `calls`, failed calls, calls per tool. The journal cuts long answers, so it cannot say what the model received.
- **The agent's stream** (`claude -p --output-format stream-json`): `answerBytes` (what the model received, the `next` member a table row adds included), `turns`, `costUsd`, tokens, and `couldNot`: the lines `CANNOT: <what>` the runner asks the agent to end with when it could not do the task. A new event shape that `parse_stream` does not know reads as 0.
- **`tools/list` over HTTP**, once per run: `toolsListBytes`, the compact `tools` array of the answer, what every session pays before its first call.
- **The checks**: `passed`. A call count above `budget` shows `OVER` and is never a verdict.

## Baseline

A plan of the todo store as `/perf` keeps its own (`tools/perf/CLAUDE.md`, "The baseline"): `mcp-eval-baseline-<area>-<model>.md`, a fenced JSON record per update, the last is the baseline. **Written only by `--update-baseline`, on the owner's word.** A count is better or worse only above `--threshold-percent` (25: a run is one noisy sample). `--baseline-file F` keeps it in a local file; a store that cannot be read gives a run with no baseline, and `--update-baseline` then writes nothing.

## In a review

A child of the umbrella `editor-mcp-agent-gaps` that changes the editor's tools runs `--only <its group>` (price first) and compares with the baseline; `--validate` proves the set against its build after a change of the control API, for free.
