---
paths:
  - "src/Modules/Rooms/**/*"
  - "tests/BECore/Rooms/**/*"
---

# RoomHub: the messages, the flush, the limits

The module: `src/Modules/Rooms/CLAUDE.md`.

`RoomHub(registry, RoomHubSettings, RandomFn, HubSink)`; `HubSink {send(ConnectionId, const String&), close(ConnectionId, reason), broadcast?}`, `MoveOnlyFunction`s of the transport (`broadcast(Span<const ConnectionId>, const String&)` is optional: one text for several connections, used when more than one needs it, `send` per id when empty); the text is valid for the call only (the hub reuses it: copy to keep). **The hub owns the one `RandomFn` and its rooms draw through a forwarding function that points at it**, so the hub is neither copied nor moved. The transport calls `OnConnected(id, now, address)` (the client's address as an opaque string, empty when unknown: then no per-address rule; compared, never logged or sent), `OnMessage(id, text, now)`, `OnDisconnected(id, now)` and, regularly, `Tick(now)`. The hub reads no clock and makes no thread: **it is single-threaded and the caller serializes every call** (the server posts transport events to a queue that one thread drains). A sink must not call back into the hub. The hub keeps **one `JsonTape`** that every `OnMessage` parses into (`ParseClientMessage(tape, text, maxBytes)`; the old signature makes a local one), so the read of a message of a known shape allocates little; the `action` and `options` documents are text in the message and a `JsonView` for the game, valid for the call. A handler never throws or trusts its input: every failure is an `error` with a stable code (`ref` is the type it answers; none if it did not parse). `EnableAccounts(RoomTicketVerifier)`, before the first connection, makes the hub take account tickets (`.claude/rules/rooms-accounts.md`): the wall clock they need is the verifier's, injected like everything else. `EnableRecords(submit)` after it makes the hub keep records; `OnRecordResult(result, now)` is then one more call that the caller serializes (`.claude/rules/rooms-records.md`).

| Message | What the hub does |
|---------|-------------------|
| `create_room` | `already_in_room`, `unknown_game`, `turn_limit_refused` ("The host's turn limit"), `too_many_rooms`, a refused `ticket` (accounts on; no code is drawn), `internal_error` (no free room code in 16 draws); else a room with a new code, the sender is host on the lowest seat; `joined`, then `lobby`. The `options` are kept as text and taped at `start`, the view goes to the game, their public part to the lobby; `public` lists the room; the room runs the turn limit the host asked for, else the server's |
| `join_room` by code and name | a refused `ticket` (accounts on; before the code is looked up, and no failed join), `unknown_room` (a failed join), `bad_name`, `game_started`, `room_full`, `account_in_room`; else `joined`, then `lobby` to everybody. The ticket is spent only when the member is in |
| `join_room` by token | `bad_token` (a failed join); else the member returns with the account it had, no ticket read: a live connection of the same member is sent `left {replaced}` and closed with reason `replaced`, then `joined`, `lobby`, and `view` (only once the game has started) to the new one |
| `choose_seat`, `start`, `action`, `leave` | `not_in_room` without a room; else the room's errors. A `stale_action` is followed by the current `view`. `leave` answers `left {left}`; the seat is freed (lobby) or played by a computer for good (game) |
| `ping` | `pong` |
| `get_record`, `delete_account` | `unknown_game` (`get_record`), `no_records`, the connection's record bucket and its one request outstanding (`rate_limited`), then the ticket (`bad_ticket`, `ticket_expired`, `ticket_used`; spent here) or `no_account`. `delete_account` first takes the account off every room, which are flushed. The answer (`record`, `account_deleted`, `storage_unavailable`) comes later, from `OnRecordResult`, to the connection that asked |
| `list_rooms` | `already_in_room`, `unknown_game`, then the per-connection list bucket (`rate_limited` with `ref: list_rooms`: no failed join, no close); else `rooms`: the rooms of that game that are public, in the lobby (a started one too when `listsStartedRooms`, never a finished one) and have a free seat, oldest first (a creation counter), at most the cap. Join from it is `join_room {code, name}`, so every rule and failed-join count of the code path applies. A private room is in no answer and its code goes to its members only |

- **Flush.** After every handled message, disconnect and `Tick`, the hub compares for each connection of the affected room the lobby revision and the game version (and seat) with what that connection was last sent and sends `lobby` and/or `view` only when they moved; the first flush that sees a room `Finished` also settles its match. So a no-op changes nothing on the wire and the room logic never names who gets what. With `HubSink::broadcast` the flush has two passes (the `lobby` to every connection behind, then the `view` to each that needs it): per connection the order is still `lobby`, `view`, across connections the messages of one flush are not interleaved. A `view` carries the receiver's turn time as of the moment it is written; time passing alone sends nothing. **The order a client sees:** `joined` (to its owner only; the only message with the token), then `lobby`, then `view` (after the start); `left` is last. The outcome of an `action` is not sent: clients learn it from the next `view`.
- **Disconnect.** In a lobby the member is removed (the host passes on, the lobby message goes to the rest); in a game it is marked away (`connected: false` in the lobby) and keeps the seat for the grace. A room is closed (and its code free again) when `Room::ShouldClose` says so: checked after every leave and disconnect and in `Tick`. Every close of a room settles a match that is not settled yet.
- **Tick.** Closes connections in no room that sent nothing for the idle timeout (`idle`; a `ping` is no activity), lets each room's computers make at most one move (a member's seat whose turn time is over counts as one: `src/Modules/Rooms/CLAUDE.md`, "Turn limit"), closes abandoned rooms, closes a lobby with no message but `ping` for `lobbyTimeout` (`left {lobby_timeout}`; the sockets stay and fall under the idle rule; a started room is not touched), and closes a finished room (members get `left {room_finished}`, stay connected, in no room) after `abandonedTimeout`; people in it can read the end until then.
- **Limits** (`RoomHubSettings`): `rate_limited` is the answer to a message over the token bucket of the connection, and after `maxRateLimitedInRow` in a row the connection is closed (`rate_limited`); a code or token that cannot exist counts as a failed join like an unknown code or a wrong token and also takes a token from the failed-join buckets of its address and of the server (an empty bucket answers `rate_limited` before the room is looked up, so it tells nothing about codes; a member's own valid token passes it), `maxFailedJoinsInRow` in a row close the connection (`too_many_failed_joins`; a successful join, and a `create_room` that succeeds, resets the count; any other message does not); a connection over `maxConnections` is closed on arrival (`server_full`); the size limit is checked by the parser first. A close goes through `sink.close` and the connection is forgotten at once (the later `OnDisconnected` is ignored).
- **When a computer takes over an absent seat:** nothing is sent at the end of the grace; clients know the player is gone (`connected: false`) and see the computer from the next `view`.
- **Browsing is polled, not pushed.** A push needs subscription state and a send to every subscriber on every join, leave and start: an amplification that no rate limit bounds. A client asks again (not faster than the bucket refills); the join path re-checks everything, so a list a few seconds old is fine. A list counts as activity for the idle timeout (a `ping` does not). No server-wide list bucket: a list is O(rooms) over 64 rooms and 20 entries, and a shared bucket would let one flooder starve the honest.

## The messages

Both tables are part of the protocol; the fields, types and reader checks are in `RoomProtocol.h`.

**Client to server** (`ParseClientMessage`):

| `type` | Members | Notes |
|--------|---------|-------|
| `create_room` | `game`, `name`, `options?`, `public?`, `turnLimitMs?`, `ticket?` (an account, `.claude/rules/rooms-accounts.md`) | `options` is handed to `ISeatedGame::Start` as a view: untrusted. `public` is the server's business, not a game option, so it works for every game; an old server ignores it and the room stays private. `turnLimitMs`: "The host's turn limit" |
| `join_room` | `code`, and **exactly one** of `name` (a new member, who may add `ticket?`) or `token` (a member returns) | the code is normalised to upper case |
| `choose_seat` | `seat` (any integer) | the range is the room's to check (`invalid_seat`) |
| `start` | | the host only |
| `action` | `version`, `action` (object) | `version` is the game version the client saw (`stale_action` when it moved) |
| `leave`, `ping` | | |
| `list_rooms` | `game` | for a connection in no room: the public rooms of that game |
| `get_record`, `delete_account` | `game`, `ticket?`; `ticket` | the records: `.claude/rules/rooms-records.md` |

**Server to client** (`Append*Message` writes, `Make*Message` returns):

| `type` | Members | When |
|--------|---------|------|
| `joined` | `room`, `player`, `token`, `seat`, `host`, `account?` (only when true) | to the new member, or to a returning one. The **token is a secret and goes to its owner only** |
| `lobby` | `room`, `game`, `phase` (`lobby`, `playing`, `finished`), `host` (the host's seat, -1 when no human is left), `seats: [{seat, kind: human\|computer\|empty, name?, connected?, account?, number?}]`, `options?`, `turnLimitMs?` | to every member when it changes. `name`, `connected`, `account` (only when true) and `number` (only when known) only for a human. `options`: the public options of the room (`Room::SetLobbyOptions`), absent when none. `turnLimitMs` only when above 0 |
| `view` | `room`, `seat`, `version`, `finished`, `view`, `actions`, `timeLeftMs?` | to a member when the game version moves or its seat changes. `view` is `ISeatedGame::GetSeatView`, `actions` is `GetSeatActions`. `timeLeftMs` is what the receiver has left of its turn limit, only while its own clock runs and in no message to anybody else: who has to act can be hidden (a claim window) |
| `error` | `code`, `message`, `ref?` | `ref` is the type of the message it answers |
| `left` | `reason` | the receiver is no longer in the room |
| `pong` | | answer to `ping` |
| `rooms` | `game`, `rooms: [{room, host, taken, seats, started, options?, turnLimitMs?}]`, `more` | answer to `list_rooms`. `room` is the code (public by the host's choice), `host` the host's name, `taken` the humans, `seats` the game's seat count. Oldest room first, at most `kMaxListedRooms`; `more` says it was cut |
| `record`, `account_deleted` | `game`, `number?`, `data?`; none | `.claude/rules/rooms-records.md` |

## Error codes

`RoomErrors`, part of the protocol; the codes of the game itself (`illegal_action`, `not_your_turn`, `invalid_seat`) are passed on as it gave them.

| Code | Meaning |
|------|---------|
| `bad_message` | not JSON or not an object, a NUL byte, nesting too deep, a missing, wrong-typed or out-of-range field, an unknown `type`, a bad `v`, a `join_room` with both or neither of `name` and `token` |
| `unsupported_version` | `v` is another integer than the server speaks |
| `message_too_large` | over the size limit |
| `rate_limited` | the connection sent too fast (hub) |
| `unknown_game` | `create_room` or `list_rooms` names a game the registry lacks (hub) |
| `unknown_room` | no room has the code; also a `code` that cannot be one (the same answer) |
| `room_full`, `not_in_room`, `already_in_room`, `not_host`, `game_started`, `not_started`, `seat_taken`, `invalid_seat` | the state does not allow it (room, hub) |
| `stale_action`, `illegal_action`, `not_your_turn` | the action (room; the last two from the game) |
| `bad_name` | `SanitizePlayerName` refuses the name |
| `bad_token` | not a well-formed token (parser), or no member of the room has it |
| `too_many_rooms` | the room limit (hub) |
| `bad_ticket`, `ticket_expired`, `ticket_used`, `account_in_room` | the account ticket (`.claude/rules/rooms-accounts.md`) |
| `no_records`, `no_account`, `storage_unavailable` | the records (`.claude/rules/rooms-records.md`) |
| `turn_limit_refused` | `create_room` asks a turn limit the server does not let a host have; the message names what it takes (hub) |
| `internal_error` | a bug on the server's side, never a client's fault |

## How the messages are written

Every message goes through the wire structs of `RoomWire.h`, whose header comment says what a writer borrows and for how long (`Append*Message` keep their signatures and bytes; the readers stay hand-checked on purpose). The `view` and `actions` of a seated game are its typed answers (`Room::GetSeatView` / `GetSeatActions`; `PerformAction` returns a `SeatedOutcome` the hub drops), and the overload of `AppendViewMessage` / `MakeViewMessage` that takes them writes each through `JsonPayload::Streamed`, with the same bytes as the text overload (that one is for fixtures that build a view by hand).

## The host's turn limit

`create_room.turnLimitMs` is a member of the protocol and not one of the game's `options`: the hub refuses a bad value when the room is made, the operator's bounds hold for every game without a change of `ISeatedGame`, and `lobby` and `rooms` show what the room really runs. Absent takes the server's (`timings.turnLimit`), 0 asks for none, above 0 is the room's own. It is fixed for the life of the room, so a guest's choice to join cannot be changed under it.

| `create_room.turnLimitMs` | Refused with `turn_limit_refused` when |
|---------------------------|----------------------------------------|
| absent | never |
| present, any value | `maxHostTurnLimit` is 0: hosts may not choose |
| above 0 | outside `minHostTurnLimit`..`maxHostTurnLimit` |
| 0 | `maxHostTurnLimit` is below the longest limit **and** the server has a limit of its own |

- **Refused, never cut:** a host that got another time than it asked for would not learn it before the table runs on it. A refusal makes no room, draws no code, is no failed join and leaves the connection as it was.
- **Why 0 counts against a cap:** no limit is longer than any cap. Where the server has no limit, saying nothing gives the same room, so refusing 0 would protect nothing.
- The floor exists because a tiny limit lets the host have computers play the others' seats. The bounds do not touch the server's own limit: the operator needs no guard from the operator.
- **Compatibility** (`kRoomProtocolVersion` did not move): a client that sends nothing gets the server's limit and ignores `turnLimitMs` of `lobby` and `rooms`, which a room without a limit leaves out. An older server ignores `create_room.turnLimitMs`; the asking client sees that in the `lobby`, which then lacks the value it asked for.

The protocol and the hub are fuzzed (`tests/Fuzz/CLAUDE.md`: `FuzzRoomProtocol`, `FuzzRoomHub`).
