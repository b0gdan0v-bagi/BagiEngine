---
paths:
  - "src/Modules/BECore/Edit/NodeFileSync*"
  - "src/Modules/BECore/Scene/NodeFileImages*"
---

# A changed node file and the instances of the loaded scenes

The detail behind `src/Modules/BECore/Edit/CLAUDE.md`, "A changed node file".

- **Made from, not on disk.** `NodeFileImages` (`BECore/Scene/`) keeps the `<node>` the instances were made from; whatever makes or compares an authored instance reads through it, so a save ahead of the apply writes no old value as an override. A file that no longer loads keeps its image. A file no scene loaded through them has none and nothing follows it; a build without the editor loads its scenes past them.
- **Under a running app** the swap sends the two events a Stop sends (`PlaySession::IsStopping()` tells them apart): an app drops its pointers into the scenes at `ScenesWillRestoreEvent` and looks up again at `ScenesRestoredEvent`. A replaced instance keeps what a save would write, values the app set in reflected fields included, and loses all other state.
- **The images of a Play.** Those that moved during a Play are put back at its Stop (or a restart of the run), ahead of the restore: the restored scenes were made from them, and against newer ones a save would write their old values as overrides. The request of the restore then takes the files into these scenes.
- **The unit** is the first instance on a path from the root with a changed file in its live subtree or in what its node file loads as. Its difference is what a save would write against the images, read with the new files, so an override written with the file's own value follows the file.
- **A unit that cannot take the change keeps all its values**, with one warning: no reference can say its difference and keep every link below, the new files make its reference unusable, a nested instance would be dropped, or a `patch-set` / `patch-add` would be skipped and the node differ. A skipped `patch-remove` or a missing anchor only warns. The images move on all the same, so the unit's next save writes its difference to the new file.
- **The swap** makes every new node before the first old one goes, between `ScenesWillRestoreEvent` and `ScenesRestoredEvent`. A new node takes the runtime id and editor flags of the old one it pairs with by name; the rest is new.
- **History:** a replacement drops the steps (in a Play those of the trial) and keeps the unsaved mark, since a list step addresses by index, which may name another element now. A change that replaces nothing keeps them, as an editor's own save of a value does, unless they hold removed content read from a changed file (`CollectHeldSources`): brought back, its old values would be saved as overrides of the new one.
- **The unsaved mark:** a clean scene gets it when a save would now write its `<scene>` otherwise, an unsaved one when that element loads as something else.
