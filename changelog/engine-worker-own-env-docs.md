# Engine docs still say a worker shares the main .env; .env.example has no WORKER_TODO_API_TOKEN

- Version: 0.57.2
- Entry: engine-worker-own-env-docs
- Date: 2026-12-19
- Bump: patch

## Changed
- `tools/todo/CLAUDE.md`, `NEW_GAME.md` and `.env.example` say that a worker folder has its own `.env`, written by `worker.py create` with the token from `WORKER_TODO_API_TOKEN` of the main `.env`. Adapt: a game adds `WORKER_TODO_API_TOKEN` to its main `.env` before creating workers.
