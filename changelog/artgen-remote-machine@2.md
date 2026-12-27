# Art generation: the editor cannot use a generator on the owner's other computer directly, only through the CI server

- Version: 1.78.0
- Entry: artgen-remote-machine
- Merge: 2
- Date: 2026-12-26
- Bump: minor

## Added
- The panel **Art Sources** (Assets → Art Sources): where art can be made (this computer, "My GPU machine", the CI, Gemini), for each whether it answers, what kinds it makes and its queue. The default source is chosen there and kept on this computer, outside the project; the Generate panel shares it. The CI's row is only a pointer to its page.
- `artgen_sources` in the control API and as an MCP tool: lists the sources and sets the default.
