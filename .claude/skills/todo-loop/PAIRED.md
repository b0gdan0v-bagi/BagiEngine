# todo-loop: paired entries

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Paired: a shared submodule's entry and the entry that waits for it

Only when section `Shared submodule` is not `none`. `<S>` is the submodule's `<R>` inside the carrying repository. An entry E of the submodule's area often blocks an entry G of the carrying repository (`todo dep add G E`). The owner can try G only on top of E, so the worker that finished E takes G at once, without E's merge.

- **When.** `worker.py candidates` decides (`pairedOn`): G is `open` and its only open blocker is E, finished (not a slice), in `review`, unmerged in `<S>`.
- **Right after E.** When this run puts E into `review`, its paired entries come next. In a worker `w<k>`: `worker.py queue <k> --add <G> --first --by-loop` (several: in `id` order) and end the run. Outside a worker the next slice of this run takes G (when `N` allows). **If E was picked by an `auto` run** (`auto-pick settle <id>` answered so), queue G only when `worker.py auto-pick check --json`, run after that settle, answers `ok` and its `allow` names G (`AUTO.md`); else report `paired <G> not queued: <not allowed | why>`. The owner can still take it from the queue or by `<id>`.
- **The branches.** Cut G's branch from the carrying repository's base, then `git -C <S> switch --detach todo/<P><E branch-id>` to put `<S>` on E's tip. The stub and slice plans start with `Paired on <S> todo/<P><E branch-id> (entry <E>): merge that first, then the pointer.` Nobody commits the `<S>` pointer in G's branch (`todo-merge` does after E's merge); the carrying repository shows `<S>` changed, which "Preconditions" allows.
- **The review** reads the carrying repository's `<base>...HEAD` with `<S>` at E's tip. A test failing here and not in the baseline is G's to explain, even when the failing code is E's.
- **The note.** `todo review` of G ends with `; paired on <S> todo/<P><E branch-id>`. `todo-merge` refuses an entry with an open blocker, so E is merged first, then G.
- **E changes later:** G is not rebuilt; the owner sends G back with remarks if it must follow.
