# todo-loop: owner steps and questions

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Owner steps (area `owner`)

The owner's own steps (a variable in Railway, a Google client, a check on production, a decision) are entries of the store area `owner`, in no rules table: no loop takes one. When a task stops on such a step (the architect's `BLOCKED` for it, a classifier skip `owner step` or `owner decision` of an entry the run would take):

1. Read `todo list --area owner --status open,deferred --json` (only the steps this token reads can be linked).
2. Link the entry to the step that fits: `todo dep add <id> <owner id> --note "<one line>"`. One step may hold many entries: never one owner entry per blocked entry.
3. Only when none fits: `todo add <new id> --area owner --for-area <area> --title "<the step, as what is missing>" --body-file -` (what to do, where, what it unblocks; never a secret, a token or a production URL), then `dep add`.

The entry is then blocked until the owner closes the step. A review note never makes an owner entry.

**A question** for the owner is an owner entry too, the only place a question goes: `todo add <new id> --area owner --for-area <area> --title "Question: <what is to be decided>" --body-file -`, the body with `**Question:**`, optional `**Options:**` (bullets `- <label> — <what follows>`, for the card's buttons), `**Recommendation:**` (mandatory, your choice and why, one line; with options it starts with the label) and `**Blocks:**`. Then `dep add <id> <owner id>` and park the asking entry ("Stopping a task"). Read the open owner entries first; one question may hold many. Never wait in the chat for an answer or leave the question only in a review note. A small reversible decision is not a question ("Small decisions").

**An answer in the chat:** the token that filed an owner step closes it, reopens it and writes its body, nothing else; no other token's step. Close one only after the owner's explicit answer in this session (for an action: after the owner says it is done), never on a guess or on what you did yourself. First the answer into the body, in the owner's words: `todo edit <owner id> --body-file - --expected-version <v>` with the old body and the line `**Owner's decision, <YYYY-MM-DD> (in chat):** <answer>` at its end, the old body and `<v>` (its `version`) from one `todo show <owner id> --json` (a 409: read again and redo, never only swap the number); then `todo close <owner id>` (a mistake: `todo edit <owner id> --status open`). A 403 means another token filed it: say so and leave it.
