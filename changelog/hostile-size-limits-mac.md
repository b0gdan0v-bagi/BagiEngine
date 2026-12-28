# Small files and connections that cost a lot of time or memory are bounded

- Version: 1.89.5
- Entry: hostile-size-limits-mac
- Date: 2026-12-28
- Bump: patch

## Changed
- UI: an HTML or CSS text made to be slow to read (many `&`, at-rules with no end, deep nesting) is read in time that grows with its length.
- Models: the box of a skinned model is computed within a total amount of work, so a file with very many clips no longer stops the first draw for long; past it some clips are sampled coarser or not at all.
- Physics: a model whose nodes place more than 4 million vertices or 16 million indices is refused as a collider, with an error that says so; collision parts past the vertex limit are refused at the import.
- Animation: one step of a timeline or a clip walks a bounded number of iterations of a very short repeat; the values stay right, and the callbacks and events of the skipped iterations are not sent.
- Remote control: the send queue of a connection counts the memory each frame takes, and at most one pong waits, so a client that pings and does not read cannot fill it.
