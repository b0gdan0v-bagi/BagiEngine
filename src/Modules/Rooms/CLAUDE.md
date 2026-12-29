# Rooms Module Guidelines

## Overview

Online play in rooms by code, with an authoritative server. The server owns the game (`ISeatedGame`, `Apps/CLAUDE.md`, "Seats"); every client is a seat and sees only what the game says that seat may see. This module is **pure code**: JSON text in, JSON text out, no sockets, no clock, no randomness of its own. A transport feeds it: `RoomServer` (`RoomServer/CLAUDE.md`) on WebSocket; the client is `RoomClient/CLAUDE.md`. Namespace `BECore`; an ordinary static library (`RoomsModule`): the wire structs of `RoomWire.cpp` register their `TypeInfo` at start-up, and `RoomProtocolWriter.cpp` uses them, so that object file is always linked.

Where to look first: `RoomHub.h` (the dispatcher), `Room.h` (seats, phases, the game, turn clocks), `RoomProtocol.h` (messages and parsers), `RoomLimits.h`, `RoomErrors.h` (error codes and close reasons). Records: `.claude/rules/rooms-records.md`; accounts: `.claude/rules/rooms-accounts.md`. Behind `RoomProtocol.h`, `RoomProtocolClientReader.cpp` reads the client's messages, `RoomProtocolServerReader.cpp` the server's (both over `RoomProtocolRead.h`), `RoomProtocolWriter.cpp` writes both kinds and `RoomPlayerName.cpp` holds the name rules.

## Protocol

JSON text, one message per WebSocket text message, `{"v":1,"type":"...", ...}` (`kRoomProtocolVersion`). A change that an old client cannot read bumps `v`; an unknown member is ignored when read. The list and record messages are additive: an old server answers them with `bad_message`, an old client ignores the answers (`ParseServerMessage` gives an unknown `type` back as ignorable). The keys of a written message are in alphabetical order: a client of another language may rely on the bytes, so a change of the order is the owner's decision.

`ParseClientMessage` never throws, aborts or asserts, whatever the bytes (the order of its checks: `RoomProtocol.h`). Every member is read with the checked helpers of `BECore/Control/ControlParams.h` over the root `JsonView` of a `JsonTape`: the order of the checks, the codes and the messages are the protocol, which is why the readers stay hand-written and `JsonDeserializer` is not used. A client string is never interned into `PoolString`. A number past a double (`1e999`) is valid JSON inside a game document: the game receives `null` for it. The game's documents (`options`, `action`, `view`, `actions`) are compact JSON **text** in the message structs.

Names are checked by `SanitizePlayerName` and may repeat: the seat tells people apart.

The tables of the messages (client and server) and of the error codes: `.claude/rules/rooms-protocol.md`.

## Room lifecycle

`Room` is pure logic over `PlayerId`: no connection, no message, no clock. A joiner takes the lowest free seat at once: no spectators. The calls, their errors and what each phase allows: `Room.h`. What a client depends on beyond that:

- `PerformAction` checks in this order: `not_in_room`, `not_started`, `stale_action`, `not_your_turn` (the member is away), then the game's own errors. A finished game moves the phase to `Finished`, also when a computer made the last move.
- **Any error of `Start` leaves the room in the lobby, unchanged.**
- A dropped member keeps the seat. Inside the grace nobody acts for it (but see "Turn limit"): not a computer, and its own `PerformAction` is `not_your_turn`. From the grace on a computer plays it until the right token takes control back, at once (a computer move is atomic). `Leave` in a game erases the member: a computer plays the seat for good and the token no longer works.
- `StepComputers` makes at most one move per call, paced by `computerDelay`. A move the game refuses is logged (seat and code, never the room code) and not retried.
- A room closes when the lobby is empty, or after the start when no member is left or every member has been away for `abandonedTimeout`; one connected human keeps it open. A finished game with people present is the hub's to close.
- After the start the host is only shown: `MarkAway` does not move it, `Leave` passes it to the connected human of the lowest seat; with no human connected there is none until a member returns and becomes the host.
- The host's `public` (`SetPublic`) is no lobby change: it never moves the lobby revision.

### Turn limit

`RoomTimings::turnLimit` (0: off) keeps a connected person who never acts from holding the table, with a clock per member's seat of a `Playing` game.

The limit is per room and fixed for its life: the one its host asked with `create_room.turnLimitMs`, else the server's (`RoomHubSettings::timings.turnLimit`). Only the hub judges the host's choice, against `minHostTurnLimit` and `maxHostTurnLimit` (a maximum of 0 forbids the choice; `.claude/rules/rooms-protocol.md`, "The host's turn limit"); `Room` just runs the value it was made with. The clocks:

- A seat **has to act** while `GetSeatActions(seat)` is not empty. In a ready check several seats do at once, with the same time as a turn: the room cannot tell them apart.
- Its clock starts when that becomes true, ends with it, and starts again only when **that seat** applies an action and still has some. Nothing else moves it (a refused action, another seat's move, a drop, a return, a replacing connection), so a client can reset neither another's time nor, by reconnecting, its own. It runs while the player is away, inside the grace too.
- From the end on, `StepComputers` plays the seat for **one** move, paced and handled like a computer's; member, token and lobby are unchanged. An action that arrives after the end but before that move is accepted.
- Clocks are brought up to date only after a game change, since asking a game for actions allocates; with the limit off they ask nothing.

## RoomHub

`RoomHub(registry, settings, RandomFn, HubSink)` is single-threaded and reads no clock: the caller serializes `OnConnected`, `OnMessage`, `OnDisconnected`, `Tick(now)` and, with records, `OnRecordResult`. A sink must not call back into the hub; the text a sink gets is valid for the call only. Every failure is an `error` with a stable code; a `close` of the sink and `left.reason` take one of `RoomCloseReasons`. What each message does, the flush order, disconnect, tick and the limits: `.claude/rules/rooms-protocol.md`.

## Room codes and tokens

A code (`RoomCode.h`) is not unique by itself: the hub draws again when a room has it, and `Room` does the same for a taken token. A token is a secret and goes to its owner only. Production draws both from `MakeSecureRandom()`; a test injects a fixed sequence.

## Limits

The values and why each exists: `RoomLimits.h`; `RoomHubSettings` repeats them as defaults for a test or an operator to override (`maxListedRooms` is clamped to the constant). The failed-join budgets of an address and of the server exist because reconnecting resets the per-connection count, not these. A connection has at most one record request outstanding.

## Tests

`tests/BECore/Rooms/`: a test file per source file (the protocol's sources are tested together, by `RoomProtocolTest`, `RoomProtocolWriterTest` and `RoomRecordProtocolTest`), plus `RoomsScenarioTest.cpp` (the whole hub in memory) and `RoomHostileTest.cpp`. `TestClient.h` has `HubHarness`: fake clients, an injected clock, and the leak check done **inside the send callback against the live game of the client's room**, so a hidden hand is judged while it is still hidden; `SetFailOnLeak(false)` only counts, for the negative control. `RecordHub.h` adds records over a memory store. `FakeSeatedGame.*` names the demo game of `RoomServer/DemoCardGame.h` and keeps the gtest leak check. The same over real sockets: `RoomServerScenarioTest.cpp`.

**A game's tests** run `HubHarness` and `HubWorld` over their own `ISeatedGame` without a copy of the headers (`<BECore/Rooms/TestClient.h>`, `<BECore/Rooms/HubTransport.h>`; the target links `RoomsModule RoomClientModule RoomServerModule`, so desktop only; the headers state the lifetime and call order rules). A registrar replaces the fake / demo games; an observer sees what the hub sends while the game is as it was then, which is where the game's own judge goes.
