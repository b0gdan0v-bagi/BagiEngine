# Hosting the room server

`BagiRoomServer` (`src/Modules/RoomServer/CLAUDE.md`) is the server of the online rooms: a headless program that speaks WebSocket and keeps the rooms in memory. The image of `tools/rooms/Dockerfile` builds it for Linux (Clang, static SDL, no window) and runs it as `nobody`. The engine's own server registers only the demo card game, so it starts with `BAGI_ROOMS_TEST_GAMES=1` and is meant for the first check; a game builds its own server target (a `main` that fills a `SeatedGameRegistry`) into the same image. The image carries the server's third-party notices as `/app/THIRD_PARTY_NOTICES.txt` (the engine's table, and in a game's image the rows of the game's own `THIRD_PARTY_NOTICES.md`); the Debian packages it installs keep theirs under `/usr/share/doc`.

```bash
docker build -f tools/rooms/Dockerfile -t bagi-room-server .      # from the engine root
docker run --rm -e PORT=9090 -e BAGI_ROOMS_TEST_GAMES=1 -p 127.0.0.1:9090:9090 bagi-room-server
curl -i http://127.0.0.1:9090/healthz                             # 200 ok
```

A game that carries the engine builds from its own root, with its server target and a preset that includes the engine's `linux-server-release`: `docker build -f engine/tools/rooms/Dockerfile --build-arg SERVER_TARGET=<target> --build-arg PRESET=<preset> -t <name> .`. The build reads `external/` (SDL, SDL_image, Vulkan-Headers), so the context must hold the checked-out submodules. The image is built for the architecture of the machine; a host that runs amd64 needs `docker buildx build --platform linux/amd64`.

**Settings.** The order is the default, then the variable, then the command-line flag (the image has no `CMD`: flags go after the image name). An empty variable is unset; a bad value stops the server with exit code 1 naming the variable.

| Variable | Flag | Default | Meaning |
|----------|------|---------|---------|
| `PORT` | `--port` | 8080 | the port to listen on (the platform sets it) |
| `BAGI_ROOMS_BIND` | `--bind` | `any` (the image sets it too) | `any` is every address, `loopback` the machine's own |
| `BAGI_ROOMS_ORIGINS` | `--origin` (repeatable) | none | the web pages that may connect, comma-separated (`https://game.example`); `*` is every page. With none, browsers are refused and programs (no `Origin`) are let in |
| `BAGI_ROOMS_MAX_CONNECTIONS` | `--max-connections` | 512 | connections the hub admits |
| `BAGI_ROOMS_MAX_PER_ADDRESS` | `--max-per-address` | 32 (the image sets 0) | open sockets of one address, 0 is off |
| `BAGI_ROOMS_MAX_ROOMS_PER_ADDRESS` | `--max-rooms-per-address` | 4 | rooms one address may have at once (0..64), 0 is off; needs the address (a per-address socket limit above 0, or trusted proxy hops) |
| `BAGI_ROOMS_LOBBY_TIMEOUT_MS` | `--lobby-timeout-ms` | 900000 | a lobby with no message but `ping` for this long is closed (`left {lobby_timeout}`), 0 is off |
| `BAGI_ROOMS_TRUSTED_PROXY_HOPS` | `--trusted-proxy-hops` | 0 | proxies in front that append to `X-Forwarded-For` (0..4): the client is the entry that many places from the right; 0 reads the socket's address |
| `BAGI_ROOMS_COMPUTER_DELAY_MS` | `--computer-delay-ms` | 800 | the pause before a computer player moves |
| `BAGI_ROOMS_RECONNECT_GRACE_MS` | `--reconnect-grace-ms` | 30000 | how long a dropped human keeps the seat before a computer plays it |
| `BAGI_ROOMS_TURN_LIMIT_MS` | `--turn-limit-ms` | 0 | how long a human who has to act may stay silent before a computer makes that one move (the seat stays theirs; 0..86400000), 0 is off. It is what a room gets when its host asks for no limit of its own: **to bound the hosts too, set the maximum below** |
| `BAGI_ROOMS_MIN_HOST_TURN_LIMIT_MS` | `--min-host-turn-limit-ms` | 10000 | the shortest limit above 0 that a host may ask for its room (0..86400000) |
| `BAGI_ROOMS_MAX_HOST_TURN_LIMIT_MS` | `--max-host-turn-limit-ms` | 86400000 | the longest one (0..86400000). Below the default it is a cap, and "no limit" is then refused too while the turn limit above is set; 0 lets no host choose. Above 0 and below the minimum, the server does not start |
| `BAGI_ROOMS_PING_INTERVAL_MS` | `--ping-interval-ms` | 20000 | liveness pings, 0 is off |
| `BAGI_ROOMS_STATS_INTERVAL_MS` | `--stats-interval-ms` | 30000 | the log line with connections and rooms, at most this often, 0 is off |
| `BAGI_ROOMS_SHUTDOWN_GRACE_MS` | `--shutdown-grace-ms` | 1000 | after SIGTERM, how long to wait for the clients to end (0..60000) |
| `BAGI_ROOMS_TEST_GAMES` | `--test-games` | off | registers the demo games `cards` and `cards-leaky`; for the first live check only |
| `BAGI_ROOMS_TICKET_SECRET` | none: environment only | none | turns accounts on: the secret with which the web page signs its tickets, 32 characters or more, **the same value as the variable of that name on the page's service** (`tools/web/ACCESS.md`, "Tickets for online rooms"). Without it a ticket is ignored and everybody plays as a guest; shorter, the server does not start |
| `BAGI_ROOMS_DATABASE` | none: environment only | none | where the records of players are kept: `sqlite:<path>` (a file, for development) or `postgres://...` (the image has both backends; a build of your own has Postgres with `ENGINE_WITH_POSTGRES=ON` and libpq). It needs the ticket secret; without it, with an unknown scheme or a backend the build lacks the server does not start. A database that cannot be reached does not stop the start: rooms play on and the writes are retried in memory, so a restart loses what is not yet stored. Without the variable nothing is kept |
| none | `--delete-account <32 hex>` | none | not a setting of a server: deletes what the database of the variable above keeps of this account in every game, serves nothing and exits (0, or 1 when it failed) |

**Behind a platform's proxy.** The platform terminates TLS: clients use `wss://<domain>`, the process speaks plain `ws://`. Every client then arrives from the proxy's address, so the per-address limit would cut everybody off together; the image sets `BAGI_ROOMS_MAX_PER_ADDRESS=0` and the global limits hold. `X-Forwarded-For` is read only with `BAGI_ROOMS_TRUSTED_PROXY_HOPS`: set it to 1 (a platform with one proxy that appends the real client as the last entry) together with `BAGI_ROOMS_MAX_PER_ADDRESS` above 0 and the per-address rules (sockets, rooms, failed joins) work behind the proxy; without both, only the server-wide limits and the lobby timeout protect the server, and the 15 minute lobby timeout drops a host who waits without touching the screen. **The failed-join budget is shared:** one client that sends wrong room codes on purpose empties the server-wide bucket (100, then one per 6 s) and no new `join_room` by code gets through until it refills; a member who comes back with a token still does. In the hosted default (no per-address rules) it is the only join budget, so keep this in mind before opening the server to strangers. A plain `GET /healthz` is answered `200 ok` without a WebSocket handshake. The log goes to stdout, line by line: the listening line, the settings, one line per connection and per refusal, the stats line; it never names a player, a room code or a token.

**Railway.** The service builds from the Dockerfile `tools/rooms/Dockerfile` (for a game: `engine/tools/rooms/Dockerfile` with the build arguments above); health check path `/healthz`; `PORT` is set by Railway; set `BAGI_ROOMS_ORIGINS` to the `https://` origin of the web service that serves the game, or browsers are refused. If the GitHub build does not clone submodules, or you do not want Railway to compile, build here and upload the binary only (below). On a redeploy Railway sends SIGTERM: the server closes every connection with 1001 `server_stopping`, waits up to `BAGI_ROOMS_SHUTDOWN_GRACE_MS` and exits 0. **A restart loses the rooms** (they live in memory); a client that reconnects is told `room_gone`. A longer drain is a larger grace together with Railway's `RAILWAY_DEPLOYMENT_DRAINING_SECONDS`. With a database, see below for what it keeps over a restart.

**Records of players.** A server keeps a record per game and account (a rating, counts of matches: what it holds is the game's) only with `BAGI_ROOMS_DATABASE` **and** `BAGI_ROOMS_TICKET_SECRET` (accounts), and only for a game that registers a record rule; the engine's demo game `cards` has one. What is stored and how a player's data is deleted, on a request too: `tools/web/ACCESS.md`, "What a room server keeps". The start line says `records postgres`, `records sqlite` or `records off`; a database that fails is named once in the log (`the storage failed`) and again when it answers.

**Postgres on Railway** (production). In the project of the room server:

1. Add a Postgres service (the dashboard's New, Database, PostgreSQL, or `railway add --database postgres`).
2. On the room server's service set the variable to a reference to the database's own, which names it on the project's private network (not `DATABASE_PUBLIC_URL`, which leaves it): `railway variables --service <room server> --set 'BAGI_ROOMS_DATABASE=${{Postgres.DATABASE_URL}}'` (`Postgres` is the database service's name; the single quotes keep the shell off the braces).
3. Redeploy the room server and look for `records postgres` in the start line and no `the storage failed` after it. The server makes its tables itself (their names begin with `bagi_room_`).

**SQLite** is for development: `BAGI_ROOMS_DATABASE=sqlite:rooms.db`, a file made when absent. In a container the file system goes with the container, so a hosted server uses Postgres.

**Backup and restore.** Turn on the backups of the database service on Railway (its volume's schedule), or dump it from your machine with a `pg_dump` at least as new as the server, over the public URL:

```bash
pg_dump --format=custom --file=rooms.dump "$DATABASE_PUBLIC_URL"
pg_restore --clean --if-exists --no-owner --dbname="$DATABASE_PUBLIC_URL" rooms.dump
```

Stop the room server for a restore, so that nothing is written beside it. A dump holds account ids and records: keep it as private as the database, and let old dumps and backups expire, since the privacy page says a deleted record lives in them only until then. **A restore brings back what was deleted after the backup**, and no list of deletions is kept anywhere: repeat the deletions that were asked for by mail; those a player made in the game since the backup cannot be told apart.

**What a restart loses.** The rooms and the running matches (a match that did not end settles nothing: a redeploy is nobody's leaving), and the writes not stored yet. While the database is away, rooms play on, a record asked for is `storage_unavailable`, and a finished match waits in memory and is tried again, for the better part of an hour, at most 256 matches at once; a server that stops goes on writing for 5 s and logs `stopped with N writes not stored`. Nothing of this is on disk.

**Deploy a prebuilt binary.** `python3 tools/rooms/build_and_deploy.py --deploy --service <name>` builds the server for `linux/amd64` in Docker on this machine (the build stage of `tools/rooms/Dockerfile`; slow in emulation on an arm machine), stages the binary and its notices with a runtime-only `Dockerfile` (debian-slim with `libstdc++6`, `libpq5` and `libsqlite3-0`, `USER nobody`, the same settings) and runs `railway up <stage> --path-as-root --service <name> --detach`: the upload is a few MB and Railway compiles nothing. `--dry-run` prints the commands. From a game: `python3 engine/tools/rooms/build_and_deploy.py --server-target <target> --preset <preset> --deploy --service <name>`. It needs Docker and the Railway CLI (logged in, the project linked); it reads and writes no secret.

**Check.** `python3 tools/rooms/docker_check.py` builds the image, runs it and plays against it (the listening and settings lines, `/healthz`, the Origin rules, a room, `docker stop` with a client connected); with `--postgres` it checks the records over a Postgres of its own (stored, kept over a restart, a database that is stopped or hangs). Manual, both need Docker (`tools/rooms/CLAUDE.md`).
