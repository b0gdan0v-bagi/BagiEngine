# Rooms Module Guidelines

## Overview

Online play in rooms by code, with an authoritative server . The server owns the game (`ISeatedGame`, `Games/CLAUDE.md`, "Seats"); every client is a seat and sees only what the game says that seat may see. This module is **pure code**: JSON text in, JSON text out, no sockets, no clock, no randomness of its own. A transport feeds it: `RoomServer` (`RoomServer/CLAUDE.md`) on WebSocket. Namespace `BECore`; an ordinary static library (`RoomsModule`): the wire structs of `RoomWire.cpp` register their `TypeInfo` at start-up, and `RoomProtocol.cpp` uses them, so that object file is always linked.

The client is `RoomClient/CLAUDE.md`.

## Files

| File | Purpose |
|------|---------|
| `RoomTypes.h/.cpp` | `ConnectionId`, `PlayerId`, `RoomTime` (`steady_clock::time_point`, always passed in), `RandomFn` (`MoveOnlyFunction<uint64_t()>`, injected), `MakeSecureRandom()` (`std::random_device`, held through a `UniquePtr`: the device cannot be moved), `RoomPhase` (`Lobby`, `Playing`, `Finished`), `SeatKind` (`Human`, `Computer`, `Empty`) and their wire names |
| `RoomLimits.h` | `RoomLimits::k*` (the constants of the table below), `RoomTimings` (grace, abandoned timeout, computer delay, turn limit) and `RoomHubSettings` (the same values as defaults, so a test overrides them; the times are its member `timings`, handed to every room with the room's own turn limit) |
| `RoomErrors.h` | `RoomErrors::k*`, the stable error codes |
| `RoomWire.h/.cpp` | The reflected wire structs (`RoomWireEnvelope`, one struct per message, `RoomWireSeat`, `RoomWireListing`); the generated `WriteJson` writes them. The envelope is their reflected parent: the generator merges its `type` and `v` into the sorted keys. Plain data structs of `RoomProtocol.h` stay plain (aggregates that clients and the fuzz seeds brace-initialise) |
| `RoomProtocol.h/.cpp` | `ClientMessage`, `ParseClientMessage`, `SerializeClientMessage`, `SanitizePlayerName`, `Append*Message` writers of the server messages, `LobbySnapshot`, `ParseServerMessage` (their inverse, for clients; an unknown `type` is ignorable). The game documents of a message (`options`, `action`, `view`, `actions`) are compact JSON **text** (`String`) in the structs; a parser has an overload that takes a caller-held `JsonTape`, the old signature makes a local one |
| `RoomCode.h/.cpp` | `GenerateRoomCode`, `NormalizeRoomCode`, `GenerateToken`, `IsWellFormedToken` |
| `RateLimiter.h/.cpp` | a token bucket over `RoomTime` |
| `RoomRecords.h` | the port between a hub and the storage of records (`.claude/rules/rooms-records.md`) |
| `RoomTicket.h/.cpp` | `RoomTicketVerifier`, `MakeRoomTicket`: the account ticket (`.claude/rules/rooms-accounts.md`) |
| `Room.h/.cpp` | `Room`: members, seats, host, lobby snapshot and revision, phase, the game (start, actions, views, computers, turn clocks), absence and return (see "Room lifecycle") |
| `RoomHub.h/.cpp` | `RoomHub`, `HubSink`: connections, rooms by code, the message handlers, the flush by revisions (see "RoomHub") |

## Protocol

JSON text, one message per WebSocket text message, `{"v":1,"type":"...", ...}` (`kRoomProtocolVersion`). A change that an old client cannot read bumps `v`; an unknown member is ignored when read. The list and record messages are additive: an old server answers them with `bad_message`, an old client ignores the answers.

**Client to server** (`ParseClientMessage`):

| `type` | Members | Notes |
|--------|---------|-------|
| `create_room` | `game` (1 to 64 bytes), `name`, `options?`, `public?`, `turnLimitMs?`, `ticket?` (1 to 512 bytes: an account, `.claude/rules/rooms-accounts.md`) | `options` is an object or absent; anything else is `bad_message`. It is kept as text and handed to `ISeatedGame::Start` as a view: untrusted. `public` is a boolean or absent (false; another type is `bad_message`): it is the server's business, not a game option, so it works for every game; an old server ignores it and the room stays private. `turnLimitMs` is the turn limit the host asks for the room ("Turn limit"): an integer from 0 (none) to the longest limit, or absent |
| `join_room` | `code`, and **exactly one** of `name` (a new member, who may add `ticket?`) or `token` (a member returns) | the code is normalised to upper case; the token is 32 lower-case hex characters |
| `choose_seat` | `seat` (any integer) | the range is the room's to check (`invalid_seat`) |
| `start` | | the host only |
| `action` | `version` (integer, 0 or more), `action` (object) | `version` is the game version the client saw (`stale_action` when it moved) |
| `leave` | | |
| `ping` | | |
| `list_rooms` | `game` (1 to 64 bytes, as in `create_room`) | for a connection in no room: the public rooms of that game; see "RoomHub" |
| `get_record`, `delete_account` | `game`, `ticket?`; `ticket` | the records: `.claude/rules/rooms-records.md` |

**Server to client** (`Append*Message` writes, `Make*Message` returns):

| `type` | Members | When |
|--------|---------|------|
| `joined` | `room`, `player`, `token`, `seat`, `host`, `account?` (only when true) | to the new member, or to a returning one. The **token is a secret and goes to its owner only** |
| `lobby` | `room`, `game`, `phase` (`lobby`, `playing`, `finished`), `host` (the host's seat, -1 when no human is left), `seats: [{seat, kind: human\|computer\|empty, name?, connected?, account?, number?}]`, `options?`, `turnLimitMs?` | to every member when it changes. `name`, `connected`, `account` (only when true) and `number` (an integer, only when known) only for a human. `options`: the public options of the room (`Room::SetLobbyOptions`, the keys of `SeatedGameInfo::publicOptions` with a boolean or integer value, at most `kMaxLobbyOptions`), absent when none; a reader keeps only booleans and integers. `turnLimitMs`: the room's turn limit, only when above 0; a reader takes an integer from 0 to the longest limit |
| `view` | `room`, `seat`, `version`, `finished`, `view`, `actions`, `timeLeftMs?` | to a member when the game version moves or its seat changes. `view` is `ISeatedGame::GetSeatView`, a client takes any value; `actions` is `GetSeatActions`, a client takes only an array (`bad_message` otherwise). `timeLeftMs` is what the receiver has left of its turn limit, only while its own clock runs and in no message to anybody else: who has to act can be hidden (a claim window). A reader takes an integer from 0 to the longest limit |
| `error` | `code`, `message`, `ref?` | `ref` is the type of the message it answers |
| `left` | `reason` | the receiver is no longer in the room |
| `pong` | | answer to `ping` |
| `rooms` | `game`, `rooms: [{room, host, taken, seats, started, options?, turnLimitMs?}]`, `more` | answer to `list_rooms`. `room` is the code (public by the host's choice), `host` the host's name, `taken` the humans, `seats` the game's seat count, `options` and `turnLimitMs` as in `lobby`. At most 20 entries, oldest room first; `more` says it was cut. A reader refuses more entries, a code `NormalizeRoomCode` would change, `seats` outside 1..64, `taken` outside 0..`seats`, and options that are not booleans and integers (the `lobby` reader drops those instead) |
| `record`, `account_deleted` | `game`, `number?`, `data?`; none | `.claude/rules/rooms-records.md` |

`ParseClientMessage` never throws, aborts or asserts, whatever the bytes (the order of its checks: `RoomProtocol.h`). Every member is read with the checked helpers of `BECore/Control/ControlParams.h` over the root `JsonView` of a `JsonTape`: the order of the checks, the codes and the messages are the protocol, which is why the readers stay hand-written and `JsonDeserializer` is not used. A client string is never interned into `PoolString`. A number past a double (`1e999`) is valid JSON inside a game document: the game receives `null` for it.

**Error codes** (`RoomErrors`, part of the protocol; the codes of the game itself, `illegal_action`, `not_your_turn`, `invalid_seat`, are passed on as it gave them):

| Code | Meaning |
|------|---------|
| `bad_message` | not JSON or not an object, a NUL byte, nesting deeper than `kMaxClientJsonDepth`, a missing, wrong-typed or out-of-range field, an unknown `type`, a bad `v`, a `join_room` with both or neither of `name` and `token` |
| `unsupported_version` | `v` is an integer other than 1 |
| `message_too_large` | over the size limit |
| `rate_limited` | the connection sent too fast (hub) |
| `unknown_game` | `create_room` or `list_rooms` names a game the registry lacks (hub) |
| `unknown_room` | no room has the code; also a `code` that cannot be one (the same answer) |
| `room_full`, `not_in_room`, `already_in_room`, `not_host`, `game_started`, `not_started`, `seat_taken`, `invalid_seat` | the state does not allow it (room, hub) |
| `stale_action`, `illegal_action`, `not_your_turn` | the action (room; the last two from the game) |
| `bad_name` | `SanitizePlayerName` refuses the name |
| `bad_token` | not 32 lower-case hex characters (parser), or no member of the room has it |
| `too_many_rooms` | the room limit (hub) |
| `bad_ticket`, `ticket_expired`, `ticket_used`, `account_in_room` | the account ticket (`.claude/rules/rooms-accounts.md`) |
| `no_records`, `no_account`, `storage_unavailable` | the records (`.claude/rules/rooms-records.md`) |
| `turn_limit_refused` | `create_room` asks a turn limit the server does not let a host have; the message names what it takes (hub) |
| `internal_error` | a bug on the server's side, never a client's fault |

`SanitizePlayerName` (rules in its header comment): strict UTF-8, no control or invisible character, ASCII spaces trimmed, 1 to 24 bytes left. Names may repeat.

## Room lifecycle

`Room` is pure logic over `PlayerId` (from 1, never reused in the room): no connection, no JSON, no clock. A joiner takes the lowest free seat at once: no spectators.

| Phase | Who may do what |
|-------|-----------------|
| `Lobby` | `AddMember(name, now, account)` (`bad_name`, `room_full`, `account_in_room`: one account, one seat; the first member is the host), `RemoveMember(player)` (the seat is free; if it was the host, the host passes to the connected human of the lowest seat; none left: no host), `ChooseSeat(player, seat)` (`not_in_room`, `invalid_seat` for any integer outside 0..N-1, `seat_taken`; the own seat is a success that changes nothing) |
| `Playing`, `Finished` | `AddMember` and `ChooseSeat` are `game_started`, `RemoveMember` refuses (use `Leave`); `PerformAction`, `GetSeatView`, `GetSeatActions`, `MarkAway`, `MarkReturned`, `StepComputers`, `Leave`, `ShouldClose` work |

`Room(code, info, random, factory, timings)`: the room gets the factory of its game (from the registry) and `RoomTimings` (`reconnectGrace`, `abandonedTimeout`, `computerDelay`, `turnLimit`; tests pass small values). `Start(host, now, JsonView options)` and `PerformAction(player, now, version, JsonView action)` take views (valid for the call, the hub's tape): `not_in_room`, `not_host`, `game_started`, then the game is made and checked (no factory, no game, or `GetSeatCount()` other than the registry's `seatCount` is `internal_error`) and started with a seed from the `RandomFn`; an error of the game's `Start` is passed on. **Any error leaves the room in the lobby, unchanged.** On success the phase is `Playing` and empty seats are played by computers. `PerformAction` checks in this order: `not_in_room`, `not_started`, `stale_action`, `not_your_turn` (the member is away), then the game's own errors; a finished game moves the phase to `Finished` (also when a computer made the last move). `GetGameVersion()` is 0 before the start. A room told to `KeepMatchRecord()` keeps who started and gives the match once with `TakeMatch()` (`.claude/rules/rooms-records.md`). `SetPublic` / `IsPublic` (the host's `public`) is no lobby change: it never moves the revision; `GetListing()` fills a `rooms` entry.

### Absence, return and computers

| Rule | Value |
|------|-------|
| `MarkAway(player, now)` | the connection dropped (after the start only; in the lobby the hub removes the member). The seat is kept; the lobby shows `connected: false` |
| inside the grace (30 s) | nobody acts for the seat (but see "Turn limit"): not a computer, and `PerformAction` of the absent player is `not_your_turn` |
| from the grace on (`now - awaySince >= reconnectGrace`) | `IsSeatComputerControlled(seat, now)` is true and `StepComputers` plays it |
| `MarkReturned(player, token)` | the right token takes control back **at once** (a computer move is atomic); `bad_token` otherwise, `not_in_room` for a player that left |
| `Leave(player)` | in a game the member is erased: a computer plays the seat for good, the token no longer works, the host passes to the connected human of the lowest seat |
| empty seats | computer-controlled from the start |
| `StepComputers(now)` | at most one move per call: the first seat that is computer-controlled or out of its turn time for which the game writes a `ChooseComputerAction` (the room tapes the text and calls `PerformSeatAction` with the view, as for a person; a game that says true but wrote no complete object is logged and its seat skipped). Waits `computerDelay` (800 ms) from the start and from the last computer move. A move the game refuses is logged (seat and code, never the room code) and not retried (returns false) |
| `ShouldClose(now)` | a lobby with no member; after the start no member left, or every member away for `abandonedTimeout` (10 min); one connected human keeps it open. A finished game with people present is the hub's to close |

`AddMember` draws a new token while one is taken, at most 16 times, then `internal_error`; the hub does the same for codes.

After the start the host is only shown: `MarkAway` does not move it, `Leave` passes it on; when no human is connected it is empty until a member returns and becomes the host.

### Turn limit

`RoomTimings::turnLimit` (0: off) keeps a connected person who never acts from holding the table, with a clock per member's seat of a `Playing` game.

The limit is per room and fixed for its life: the one its host asked with `create_room.turnLimitMs`, else the server's (`RoomHubSettings::timings.turnLimit`). Only the hub judges the host's choice, against `minHostTurnLimit` and `maxHostTurnLimit` (`.claude/rules/rooms-protocol.md`, "The host's turn limit"); `Room` just runs the value it was made with. The clocks:

- A seat **has to act** while `GetSeatActions(seat)` is not empty (in a ready check several seats at once, with the same time as a turn: the room cannot tell them apart). Its clock starts when that becomes true, ends with it, and starts again only when **that seat** applies an action and still has some. Nothing else moves it (a refused action, another seat's move, a drop, a return, a replacing connection), so a client can reset neither another's time nor, by reconnecting, its own. It runs while the player is away, inside the grace too.
- From the end on, `StepComputers` plays the seat for **one** move, paced and handled like a computer's; member, token and lobby are unchanged. An action that arrives after the end but before that move is accepted.
- Clocks are brought up to date only after a game change, since asking a game for actions allocates; with the limit off they ask nothing.

## RoomHub

`RoomHub(registry, settings, RandomFn, HubSink)` is single-threaded and reads no clock: the caller serializes `OnConnected`, `OnMessage`, `OnDisconnected` and `Tick(now)`; a sink must not call back into the hub; the text a sink gets is valid for the call only. `HubSink::broadcast` (optional; empty: `send` per id) takes one text for several connections so a transport encodes it once; `Flush` has two passes (the `lobby` to every connection behind, then the `view` to each that needs it), so per connection the order is still `lobby`, `view`, but across connections the messages of one flush are not interleaved. Every failure is an `error` with a stable code. The message table, the flush order, disconnect, tick and the limits: `.claude/rules/rooms-protocol.md`.

## Room codes and tokens

- A code is 5 characters of `ABCDEFGHJKLMNPQRSTUVWXYZ23456789` (32 characters: no `I`, `O`, `0`, `1`), taken 5 bits at a time from **one** word of the `RandomFn`, so every character is equally likely. `NormalizeRoomCode` upper-cases ASCII letters and refuses everything else. The code is not unique by itself: the hub retries when a room has it.
- A token is 128 bits (two words) as 32 lower-case hex characters. Production uses `MakeSecureRandom()`; a test injects a fixed sequence.

## Limits

Constants in `RoomLimits.h`; `RoomHubSettings` repeats them as defaults (`maxListedRooms` is clamped to the constant).

| Limit | Value |
|-------|-------|
| client message | 16 KiB (`kMaxMessageBytes`), JSON nesting 32 (`kMaxClientJsonDepth`: `options` and `action` are kept as text and a game may read them recursively, a 16 KiB message could be 8000 levels deep) |
| server message a client reads | 1 MiB, JSON nesting 128 (`kMaxServerMessageBytes`, `kMaxServerJsonDepth`: a client that reads a deep `view` recurses) |
| player name | 1 to 24 UTF-8 bytes |
| game name | 1 to 64 bytes |
| rooms, connections | 64, 512 |
| per-connection rate | burst 20, then 10 per second (`RateLimiter`); the connection is closed after 5 `rate_limited` in a row |
| `rooms` answer, `list_rooms` | 20 entries (`kMaxListedRooms`); a bucket per connection, burst 5 then one per 2 s |
| `get_record`, `delete_account` | a bucket of their own per connection, burst 5 then one per 2 s, and one outstanding |
| failed `join_room` in a row | 5, then the connection is closed (guessing a code or token) |
| failed joins of an address, of the server | bucket 10 then 1 per 30 s; 100 then 1 per 6 s (reconnecting resets the per-connection count, not these) |
| rooms of one address | 4 at once (`too_many_rooms`; follows the room's life, 0 is off) |
| lobby with no message but `ping` | 15 min (0 is off) |
| idle connection that is in no room | 30 s |
| reconnect grace | 30 s |
| abandoned room | 10 min |
| computer move delay | 800 ms (0 in tests) |
| turn limit | the server's: off, at most 24 h; one a host asks above 0: from 10 s up to 24 h unless the operator narrows it |

`RateLimiter(burst, perSecond)`: a bucket that starts full at its first call, `TryTake(now)` takes one token. A burst below 1 is 1; a rate of zero, below zero or NaN adds nothing; a time that goes back is no time.

## Tests

`tests/BECore/Rooms/`: a test file per source file (`Room` has `RoomLobbyTest` and `RoomPlayTest`; `RoomListTest` is the hub's list) plus `RoomsScenarioTest.cpp` (the whole hub in memory: play, drops and returns, two rooms, hostile and random input) and `RoomHostileTest.cpp` (tokens across rooms, nothing after leaving, the wire judge, out-of-turn replays). `TestClient.h` has `HubHarness`: fake clients that record every text, an injected clock, and the leak check done **inside the send callback against the live game of the client's room**, so a hidden hand is judged while it is still hidden; `SetFailOnLeak(false)` only counts, for the negative control. `RecordHub.h` is a harness with records over a memory store, the requests run by the test; `TestRandom.h` has the deterministic `RandomFn`; `FakeSeatedGame.*` names the demo game of `RoomServer/DemoCardGame.h` and keeps the gtest leak check. The same over real sockets: `RoomServerScenarioTest.cpp`.

**A game's tests** run `HubHarness` and `HubWorld` over their own `ISeatedGame` without a copy of the headers (`<BECore/Rooms/TestClient.h>`, `<BECore/Rooms/HubTransport.h>`; the target links `RoomsModule RoomClientModule RoomServerModule`, so desktop only; the headers state the lifetime and call order rules). A registrar replaces the fake / demo games; an observer sees what the hub sends while the game is as it was then, which is where the game's own judge goes. Pinned by `RoomHarnessGameTest.cpp`.
