# Editor: art that has arrived from another machine has no panel of its own to look through and choose from

- Version: 1.72.0
- Entry: artgen-inbox-panel
- Date: 2026-12-26
- Bump: minor

## Added
- The panel **Art Inbox** (Assets → Art Inbox): the finished orders under the project's `artgen/out/` and on the server of "My GPU machine", with pictures, sounds and models to look at, choose, reject and accept into the project. The choice is kept on this computer (`artgen/out/inbox.json`) until the order API can carry it.
- `artgen_inbox` in the control API and as an MCP tool: lists what has arrived and sets the choice. `artgen_accept` takes `order`.
