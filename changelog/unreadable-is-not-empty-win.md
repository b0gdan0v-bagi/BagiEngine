# A file that cannot be read is not taken for an empty one

- Version: 1.97.3
- Entry: unreadable-is-not-empty-win
- Date: 2026-12-29
- Bump: patch

## Changed
- A file of the editor that is held or cannot be read (preferences, shortcuts, panels, terminal chats, projects, the export choice, orders of the GPU machine, the art inbox) is no longer written over with defaults. The editor says so once, tries again about every 2 s, and keeps what was changed meanwhile.
- While the orders file of the GPU machine cannot be read or written, a new order is refused: the file may hold one that is on its way, and an order is never sent twice.
- A migration run fails, naming the path, on a manifest or on an `*.xml` or a folder of a `config` folder that it cannot read; before, it passed them over. A link that leads nowhere counts as such.
- A migration writes documents before content files and rewrites no content file in place when a document failed, so the project still counts as old and the next run takes it up. A rename that an interrupted run left half done is finished.
