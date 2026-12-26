---
name: todo-loop
description: Works through the entries of the todo store one by one, each in its own local branch todo/<P><id> cut from the base branch of its repository, with a classifier, an architect, developers and a reviewer as separate agents, and leaves the last finished branch checked out in status review so the owner can try it live. With `close` it finishes merged branches (closes the entry in the store). Use when the user asks to run the todo loop, work through the todo list on its own, take the next todo entry, list what the loop could take, or says a todo branch is merged and its entry should be closed.
---

# todo-loop (Claude Code)

Read `SPEC.md` next to this file and follow it. It is the loop's contract: the steps, the markers
`NOT TAKEN`, the plans `todo-loop-<id>.md`, `[followup]`, the store commands. Its mode files (the
table "When to read which file") lie next to it. This file only names the Claude Code equivalents.

- **Subagents.** Start the role agents with the Agent tool and `subagent_type` set to the agent's
  name (`todo-classifier`, `todo-architect`, `todo-developer`, `todo-reviewer`), one at a time, in
  the foreground. The agent files are `.claude/agents/todo-*.md`.
- **Models.** Add `--runtime claude` to `worker.py roles`; the `model` and `effort` of a step in its
  answer are the Agent tool's.
- **Reports.** `worker.py report` writes the store feed; copy the same text to the session it prints
  with `SendMessage`, or stop at `panel`.
- **Rules file.** As the spec says: `todo-project.md` at the root, else
  `.claude/rules/todo-project.md` (the same order in the OpenCode wrapper and in every role agent).
- **Plans.** `~/.claude/plans/`.
- **Skills.** `~/.claude/skills/`.
- **Permissions.** The Claude tool permissions are the agent frontmatter's `tools` and the session's
  settings; no `git push`, no deploy, no `reset`/`force`.
