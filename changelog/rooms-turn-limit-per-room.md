# Rooms: the host chooses the turn limit of a room

- Version: 0.34.2
- Entry: rooms-turn-limit-per-room
- Date: 2026-12-03
- Bump: patch

## Added
- `RoomClient::Host` takes an optional `turnLimit` (`create_room.turnLimitMs`): nothing takes the server's limit, 0 asks for none, above 0 is the room's own for its whole life.
- `turnLimitMs` in `lobby` and in the entries of `rooms`, read as `turnLimit` of the lobby and of a listed room; absent when the room has no limit.
- `RoomHubSettings::minHostTurnLimit` and `maxHostTurnLimit` (10 s and `RoomLimits::kMaxTurnLimit` by default) with flags of the room server: a limit outside them is refused with the new error `turn_limit_refused`. A maximum of 0 lets no host choose.
