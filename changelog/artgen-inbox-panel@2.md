# Editor: art that has arrived from another machine has no panel of its own to look through and choose from

- Version: 1.76.0
- Entry: artgen-inbox-panel
- Merge: 2
- Date: 2026-12-26
- Bump: minor

## Added
- The choices of an order of "My GPU machine" travel both ways through the generation service: what is chosen or rejected on another page or computer shows in the Art Inbox, and the other way round. Choices kept on this computer before are sent once; where both sides differ, the mark made here wins. Two computers see each other's orders when their tokens have the same `--name`.

## Changed
- `artgen_inbox` with `choice: none` takes the mark off a set's pick too, in the inbox only.
