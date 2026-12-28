# Python tools: shared helpers for files, processes and settings, and tools that report their failures

- Version: 1.89.3
- Entry: python-tools
- Date: 2026-12-28
- Bump: patch

## Changed
- Tools: the copies of a safe file replace, a kill of a process tree, a `.env` reader, a file hash and a plain git call are one set of modules in `tools/common/`.
- Tools: `tidy_fix.py` runs with another clang than the one that built the project, reads quoted Windows commands and counts a file clang-tidy could not check as failed.
- Tools: `format_sources.py`, `tidy_fix.py` and `strip_pch_includes.py` with `--changed` fail when git cannot say what changed, instead of doing nothing, and leave deleted files out.
- Tools: `stress_post.py` and `stress_matrix.py` keep their table on a console that lacks a character of it.
- Agent remote: a command that was killed no longer leaves the token store locked.
