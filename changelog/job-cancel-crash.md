# job_cancel crashes the program

- Version: 1.85.1
- Entry: job-cancel-crash
- Date: 2026-12-27
- Bump: patch

## Changed
- `job_cancel` (control API and the editor's MCP server) no longer crashes the program, or answers with the state of another job, when the cancelled job ends at once and 32 finished jobs are already kept.
