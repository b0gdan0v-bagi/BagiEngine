# The wire judge of the room tests does not take a player's name for a card

- Version: 1.91.1
- Entry: fuzz-roomhub-judge-card-name
- Date: 2026-12-28
- Bump: patch

## Changed
- The judge of the room tests, of the RoomHub fuzz target and of `tools/rooms/smoke.py` leaves out the players' names (`lobby.seats[].name`, `rooms[].host`), so a player called `c2_2` is not reported as a leaked card. The same id anywhere else in the message still is.
