# RoomStore Module Guidelines

Where a server keeps what a game keeps about its players: one record per game and account, and the ids of the matches already applied. What a record is, when a match reaches the store and why: `.claude/rules/rooms-records.md`.

Built only with `ENGINE_WITH_REMOTE_CONTROL` (a store is for a server). Module order: after `Rooms`, before `RoomServer`. No sockets, and no thread but the worker's, so a server of another kind can use it.

| File | Content |
|------|---------|
| `IRoomStore.h` | the interface and `RoomStoreErrors`. Blocking, one thread at a time; a call connects when it has to |
| `RoomRecordStep.h/.cpp` | what every backend does between reading and writing: the rule, the check of what it left, the answer. A new backend goes through it, so none stores what another refuses |
| `MemoryRoomStore.h/.cpp` | a store that dies with its object, for tests |
| `SqliteRoomStore.h/.cpp` | the store in a SQLite file |
| `PostgresRoomStore.h/.cpp` | the store in a Postgres database |
| `RoomStoreRun.h/.cpp` | one `RoomRecordRequest` of a hub run against a store, with the record rule of the registry |
| `RoomStoreWorker.h/.cpp` | the thread that runs the requests of a hub in order: retries, caps, the drain at `Stop()` (`.claude/rules/rooms-records.md`, "Storage") |
| `MakeRoomStore.h/.cpp` | the store of a database URL; its errors never quote the URL |
| `RoomStoreContract.h/.cpp` | the contract of `IRoomStore` as checks without gtest, so that they also run against a real database |
| `../../check/main.cpp` | `BagiRoomStoreCheck`: those checks against the database of `BAGI_ROOMS_DATABASE`, which it writes to |

## SQLite

The system's library, found by CMake; nothing is vendored (`THIRD_PARTY_NOTICES.md`, "System libraries of the room server"). `BE_ROOMSTORE_SQLITE` is 1 or 0: without SQLite the module builds and `MakeRoomStore` refuses `sqlite:`, so a game builds on a machine that has none. It is for development and tests.

- WAL with `synchronous = FULL`: a record that was reported as stored stays.
- A write transaction is `BEGIN IMMEDIATE`, and the connection has a busy timeout: a second process on the file (an operator's deletion beside a running server) waits for the lock instead of failing at its commit.
- A call that fails on the storage closes the connection and the next one opens it anew.
- Errors name the operation and SQLite's code, never `sqlite3_errmsg` or the path.

## Postgres

The system's libpq, for production: only with `ENGINE_WITH_POSTGRES` (`BE_ROOMSTORE_POSTGRES`; the preset of the server image), and no header but the `.cpp` sees it. A game or a developer without libpq builds everything else, and `MakeRoomStore` refuses `postgres://`. A URL that libpq cannot read is refused there too; one that it reads but cannot reach is not.

- **Every wait is bounded on this side** (the non-blocking calls of libpq and `poll`): a database that keeps its connection and answers nothing would otherwise hold the worker, and so the stop of the server, for ever. The server-side limits set in each transaction only free what a given-up call left behind. The lookup of the host's name is the one wait outside it: the system's resolver bounds that.
- One transaction per write, under one advisory lock for all writers: without it two applies would each add to the record the other had read, and a match being written would put back what a deletion removed. `READ COMMITTED` is set by the store, since a database's default may be stricter and would then read from before the lock.
- A connection that the server closed while idle is replaced before the next call; a call that fails drops its connection.
- Errors name the operation and the SQLSTATE. No text of libpq is passed on or printed (the notices too): it can quote the URL or a value.

## Schema

`bagi_room_schema(version)`, `bagi_room_matches(match_id, game, applied_at)` with no account in it, `bagi_room_records(game, account, data, number, updated_at)`, one row per game and account and no row for an empty record. A database of a newer version is refused and left as it is. A change of the tables adds a version with the step from the one before; other tables may live beside these.

## Tests

`tests/BECore/RoomStore/`: the contract over memory and over a SQLite file, and the worker over `ScriptedRoomStore.h` (a store that a test makes fail or stall). On a Mac a build without SQLite fails them; elsewhere they skip. The Postgres backend has no gtest: it is held to the contract by `python3 tools/rooms/docker_check.py --postgres` (manual; run it after a change of that backend or of the contract). A promise of `IRoomStore` that every backend must keep goes into `RoomStoreContract.cpp`, not into the test of one.
