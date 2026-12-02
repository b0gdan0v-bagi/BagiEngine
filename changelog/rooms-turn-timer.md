# Rooms: a limit for a silent player's turn

- Version: 0.34.0
- Entry: rooms-turn-timer
- Date: 2026-12-02
- Bump: minor

## Added
- `RoomTimings::turnLimit` (0, the default, is no limit) and the room server's `--turn-limit-ms` / `BAGI_ROOMS_TURN_LIMIT_MS`: a person's seat that has to act and stays silent for that long gets one move of the computer and stays the person's.
- `timeLeftMs` in the `view` message of the seat whose time runs, and `RoomClient::GetTurnDeadline()` for a countdown. Without a limit the messages are as before.
- `Room::GetTurnTimeLeft`.

## Breaking
- `Room::PerformAction` takes the time the action arrived as its second argument. Adapt: pass the `now` the hub or the test uses for the room's other calls.
