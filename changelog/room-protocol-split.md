# The room protocol's source is split by who reads it

- Version: 1.95.4
- Entry: room-protocol-split
- Date: 2026-12-29
- Bump: patch

## Changed
- `RoomProtocol.cpp` is now the readers of the client's and the server's messages, the writers and the rules of a player's name, in files of their own. `RoomProtocol.h` and the protocol are the same.
