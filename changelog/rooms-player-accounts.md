# Rooms: accounts of signed-in players, and their match records

- Version: 0.34.8
- Entry: rooms-player-accounts
- Date: 2026-12-03
- Bump: patch

## Added
- Accounts in rooms: the web page signs a ticket for a signed-in player (`/ticket`) and the room server checks it. On with `BAGI_ROOMS_TICKET_SECRET`, the same value on the page and on the room server; without it everybody plays as a guest, as before. `RoomClient::Create` and `Join` take the ticket as a last, optional argument.
- A record per game and account: a game overrides `ISeatedGame::WriteMatchResult` and gives `SeatedGameRegistry::Register` a `SeatedRecordRule`, which turns the old records and a match's result into the new ones. A game without a rule keeps nothing.
- The module `RoomStore`: records in memory, in SQLite or in Postgres, written on a thread of its own. On with `BAGI_ROOMS_DATABASE` (`sqlite:<path>` or `postgres://...`), which needs the ticket secret. `ENGINE_WITH_POSTGRES` builds the Postgres backend; the Linux server preset has it on.
- `RoomClient::RequestRecord`, `GetRecord`, `DeleteAccount` and `HasAccount`; a seat's public number (such as a rating) in the lobby.
- The room server's `--delete-account <id>` deletes what the database keeps of one account.

## Changed
- `RoomClientEventKind` has two new values at its end, `RecordChanged` and `AccountDeleted`: a `switch` over it without a `default` warns until it handles them.
- The privacy page says what a room server may keep of a player and how it is deleted.
