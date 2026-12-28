# Closing or switching no longer loses typed work

- Version: 1.89.1
- Entry: leave-question
- Date: 2026-12-28
- Bump: patch

## Changed
- Closing the window in the Play run mode over unsaved scene edits goes back to the editor, stops the Play and asks Save / Discard / Cancel. After Cancel the Play stays stopped.
- "Update and restart" waits while a field holds typed text, and the Preferences keep what was typed when they close.
- The windows of a node file and a material write a typed value when they hide or another item takes the focus. A drag the mouse still holds is dropped.
- A window that gets its document later, such as after a repaired file, takes Undo and Save without a new click.
- In the sprite library a click in the atlas picture selects at the release, so a group or name being typed goes to its own sprite.
