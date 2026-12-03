---
paths:
  - "src/Modules/Games/**/*"
  - "src/Modules/Rooms/**/*"
  - "src/Modules/RoomStore/**/*"
  - "src/Modules/RoomServer/**/*"
  - "src/Modules/RoomClient/**/*"
  - "tests/BECore/Rooms/**/*"
  - "tests/BECore/RoomStore/**/*"
---

# Records of players in rooms: the contract

A room server may keep one record per game and account (`.claude/rules/rooms-accounts.md`: what an account is). The engine knows no rating and no statistics: a record is the game's, and the engine reads nothing of it but its form.

## The game's side (`Games`)

- `ISeatedGame::WriteMatchResult` writes one object: what the game's rule needs of the match as it stands, finished or not. It goes to the rule only, never to a client.
- `Games/SeatedRecords.h`: `SeatedRecord` is `data` (empty, or the text of a JSON object that only its owner sees) and an optional integer `number`, public in a room. `SeatedMatch` is a match id, `finished`, the result and one `SeatedMatchSeat` per seat: person or computer, account or guest, `Present`, `Away` or `Left`. The facts are for every seat because what counts is the game's to say.
- `SeatedRecordRule` is registered with the game (`SeatedGameRegistry`). `records[i]` comes with the old record of `seats[i]` and leaves with the new one; only entries with an account are stored; false stores nothing. It is pure: it runs on the storage thread, inside the transaction, touches no game object and no shared state. A game without a rule keeps nothing.

## When a match is settled (`Rooms`)

- Only in a hub with records enabled, for a game with a rule, when at least one seat started with an account. The room takes the roster at the start (who held each seat) and a match id of 128 random bits, drawn after the game's seed and only for such a room, so that nothing else draws differently.
- Exactly once: when the room's phase becomes `Finished`, or when a started room that is not settled yet is closed (everybody left, or all away for the abandoned timeout; `finished` false). A reconnect, a later close of a finished room and a repeated call give nothing more.
- The end of a seat at that moment: `Left` (the member sent `leave`: after the start nothing else takes a member out), `Away` (its connection is down), `Present`.
- The game's result is read at that moment too; one that is no complete object is logged and left empty. A match whose accounts were all deleted before it ended is still applied and stores nothing.
- A server that stops or restarts settles nothing: the rooms are lost, and that is nobody's leaving.

## The port (`Rooms/RoomRecords.h`)

The hub stays pure and single-threaded: `RoomHub::EnableRecords(submit)` (after `EnableAccounts`, before the first connection) hands out `RoomRecordRequest {id, op: Apply | Read | Delete, connection (0: the hub's own), game, account, match}`; the caller brings `RoomRecordResult {id, op, connection, game, account, ok, records}` back through `OnRecordResult(result, now)`. The results of successful requests come in the order of the requests. `submit` must not call back into the hub. `RoomStore/RoomStoreRun.h` runs one request against a store with the registry's rule.

A successful result of an `Apply` or a `Read` sets the numbers in every room of its game, which is flushed; after an `Apply` each connected member of such a room whose account the result holds is then sent its `record`. A result may come for a room that is gone: what was stored stays and nobody is told. A failed one changes no room.

## Storage (`RoomStore`)

- `IRoomStore` (`src/Modules/RoomStore/CLAUDE.md`): `Open`, `ApplyMatch` (one transaction, idempotent by match id: a known id changes nothing and answers the current records), `ReadRecord`, `DeleteAccount` (every game). `storage_unavailable` is worth a retry; `record_rule_failed` (the rule said false, or left data that is no object or past `RoomLimits::kMaxRecordDataBytes` / `kMaxRecordJsonDepth`) stores nothing, marks no id and is not retried.
- Backends: memory (tests), SQLite (development and tests), Postgres (production). The tables hold ids of applied matches without an account, so that deleting an account stays one deletion; one record per game and account and no history. A record that the rule leaves empty makes no row. Values are bound parameters, never pasted into SQL. A later store of accounts and state may sit beside them, keyed by the same account id.
- `RoomStoreWorker`: one thread and one FIFO; `Submit` never blocks and every request taken gives one result. It opens the store first, so that a database it cannot use shows in the log at the start. A failed `Apply` stays at the head and is retried (1 s, doubling to 30 s, at most 100 tries, then dropped with a log line); at most 256 applies wait (the newest is dropped with a log line). While the head waits for a retry, a `Read` or `Delete` is answered `ok = false` at once and is not run, so nothing overtakes an unsaved match; so is one over the cap of waiting reads and deletions (`rooms-server-threats.md`). `Stop()` fails the waiting reads, writes the rest within a drain time (5 s on the server; a call that is running is waited for) with the delays starting over, and logs the count lost. There is no second store on disk: what is unwritten at a restart is lost.
- **No log line holds an account id, a record, a database URL or a libpq message of a failed connection** (it can quote the URL): operation, error code, SQLSTATE and counts only.

## Protocol (`v` 1, additive)

- `get_record {game, ticket?}`: with a ticket, the record of the ticket's account (anywhere; the ticket is redeemed); without, of the account of the sender's seat. `delete_account {ticket}`: always a ticket, also in a room, because a deletion cannot be undone and wants fresh proof.
- `record {game, number?, data?}` (`data` an object, absent with `number` for no record) answers `get_record` and is pushed after a match is stored to every connected member whose account it holds. `account_deleted {}`.
- `lobby.seats[].number?`: the public number of a seat with an account, an integer, only when known.
- Error codes: `no_records` (the server keeps none, or the game has no rule), `no_account` (`get_record` without a ticket and without an account on a seat), `storage_unavailable`.
- The order of checks for both requests: the connection's general bucket; `unknown_game` (`get_record`); `no_records`; a second bucket per connection (burst 5, one per 2 s) and one request outstanding per connection (`rate_limited`); the ticket (`bad_ticket`, `ticket_expired`, `ticket_used`), or `no_account`. A refused request redeems nothing and is no failed join. A ticket is spent as soon as its request is taken, whatever the storage then says.
- The answer is found by connection and request id: a connection that closed gets nothing, and neither does a later one of its number.
- `delete_account` detaches the account from every live room at once (members and rosters: the seat plays on as a guest, `account` and `number` leave the lobby), then asks the store; `account_deleted` only after the store did it. One that fails leaves the account detached, and the client asks again with a new ticket.
- The hub reads a member's number when it joins or creates with an account (a request of its own), and sets numbers from every successful result in every room of that game.
- No account id and no ticket in any server message or log line.

## The client (`RoomClient`)

- `RequestRecord` and `DeleteAccount` go over a connection without a room (opened when there is none), or over the room's own when the address is its: a ticket meant for one server never goes to another. The text with a ticket is kept in no member past its send.
- The record a client holds is the last `record` of its connection. On `account_deleted` it takes the ticket to have been its own player's and clears `HasAccount()`. What a seat really holds is `lobby.seats[].account`, also after a deletion that failed when the hub had already detached the account.

## The server

`BAGI_ROOMS_DATABASE`, from the environment only (it holds a password): `sqlite:<path>`, `postgres://...` or `postgresql://...`; empty is no records. Set without `BAGI_ROOMS_TICKET_SECRET`, with an unknown scheme or for a backend the build lacks, the server exits 1 naming the variable, never the value. A database that cannot be reached does not stop the start: a storage failure must not stop rooms. The server makes a worker for each run (`Start()` to `Stop()`), submits and takes results on the hub thread, and stops it after that thread has ended, so every write the hub handed out gets the drain. The settings line says `records sqlite|postgres|off`. `--delete-account <32 hex>` is the operator's deletion: it opens the database of the variable, deletes, exits 0 (1 on failure) and serves nothing. There is no tombstone, so no id is kept after a deletion: a match running at that moment may write the record again. What a person is told about their record is the privacy page of `tools/web/serve.py`: a change of what is stored, shown or deleted changes that text, and `tools/web/ACCESS.md` ("What a room server keeps": the deletion on a request by mail) with it. Hosting and backups: `tools/rooms/README.md`.
