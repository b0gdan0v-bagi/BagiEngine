---
name: tidy-fix
description: Runs clang-tidy fixes on project sources (readability-braces-around-statements). Use when the user asks to add braces around if/for/while, enforce "always { }", or run tidy-fix. Run manually once a week or before a PR — not a required step on every commit.
---

# Tidy Fix (BagiEngine)

Runs `clang-tidy readability-braces-around-statements --fix` on project sources to add `{ }` around `if`/`for`/`while`/`do` bodies. Always follow with **Clang-Format** to restore consistent style.

## When to Use

- User asks to add braces, enforce "always `{ }`", or run tidy-fix / clang-tidy fixes.
- Recommended frequency: weekly or before a PR.

## How to Run

### From Terminal or Agent

From the **project root**:

```bash
# Only files with uncommitted changes
python CI/scripts/tidy_fix.py --changed

# All sources of the scope below
python CI/scripts/tidy_fix.py --all
```

With **uv**:

```bash
uv run python CI/scripts/tidy_fix.py --changed
```

Non-standard build directory:

```bash
python CI/scripts/tidy_fix.py --changed --build-dir build/<preset>
```

**After running**, apply Clang-Format to restore consistent style:

```bash
python CI/scripts/format_sources.py --changed
```

Recommended order:

1. Run `tidy_fix.py` with `--changed` first.
2. Re-run Clang-Format on changed files.
3. Inspect diff for behavioral edits around transformed control-flow statements.
4. Run quick build/tests for touched modules before commit.

## Requirements

- **clang-tidy** on `PATH`, or **LIBCLANG_PATH** set to the LLVM bin directory (same as for clang-format).
- **compile_commands.json**: requires at least one CMake configuration (`cmake -B build/...`). The script finds `build/*/compile_commands.json` automatically.
- Script: [CI/scripts/tidy_fix.py](CI/scripts/tidy_fix.py).
- Config: [.clang-tidy](.clang-tidy) in the project root.

## Scope

| Scope   | Files                                                 |
|---------|-------------------------------------------------------|
| Changed | Git-modified files (staged + unstaged), `.cpp`, `.c` |
| All     | All `.cpp`, `.c` under `src/`, `config/`, `tools/stress/`, `tools/demo/`, `tools/player/` |

**Ignore:** Reads [.clang-format-ignore](.clang-format-ignore) (required). Same exclusions as clang-format — `external/`, `build/`, `.venv/`, vendored modules.

## Result

A non-zero exit of the script means that something was not processed: a file whose clang-tidy exited non-zero is listed as failed with its diagnostics (with compile errors no fix is applied to it; under `--all` a source the preset does not build can fail so), and a git that fails under `--changed` is an error, not an empty list. Untracked files are not in `--changed`.

## Side-Effect Checks

- `readability-braces-around-statements` should be mostly mechanical, but always check nearby single-line conditionals for altered intent.
- Avoid combining tidy-fix with unrelated refactors in one change set.
