# Rooms Tools Guidelines

## Overview

`smoke.py`: the smoke test of the room server (`src/Modules/RoomServer/CLAUDE.md`). It starts the built `BagiRoomServer --test-apps` as a process of its own and plays from this one, over real sockets, with the WebSocket client of `tools/control/` (`BagiControlClient`: only `connect`, `send_text`, `receive_text`; the engine has no Python dependency and this tool no copy of the frame code). Standard library only, Python 3.10+.

The same scenarios run in the gtest executable against the server in its own process (`RoomServerScenarioTest`); this one proves the real executable: its arguments, the listening line, the signal handling, the exit code.

With `--probe <BagiRoomClientProbe>` (`ctest` passes it when the target is built; `--preset` finds it next to the server) it also runs the C++ client of `RoomClient` from a process of its own. Without a probe those scenarios are skipped with a line.

Hosting the server (the image, the settings, Railway) is the operator's text in `README.md` of this folder; this file holds the contracts of the tools.

## Running

```bash
python3 tools/rooms/smoke.py --exe build/macos-debug/bin/BagiRoomServer
python3 tools/rooms/smoke.py --preset macos-debug
python3 tools/rooms/smoke.py --exe build/macos-debug/bin/BagiRoomServer --probe build/macos-debug/bin/BagiRoomClientProbe
ctest --preset macos-debug -R BagiRoomServerSmoke
```

Exit code 0 passed, 1 failed (the message says what and, for a server that died, the tail of its log), 77 skipped (no executable; ctest reads it as skipped). Each scenario starts a fresh server on `--port 0` and reads the port it chose from its `BagiRoomServer listening on ws://...` line on stdout, so there is no port race and no retry. At the end the server gets SIGTERM and must exit 0 (on Windows it is terminated and the exit code is not checked).

## Scenarios

No time limit of `smoke.py` or `hostile.py` decides a passing run: a wait ends on what the server does, and its limit only ends a hung one.

A hand of two humans and two computers; a human that drops mid-hand (reconnect grace 300 ms) and returns with its token; two humans who never act on a server with `--turn-limit-ms` (the hand finishes, no faster than their turns waited out; both keep their seats; `timeLeftMs` is on exactly the views with actions; the `lobby` carries the server's limit); the same silent hand on a server without a limit in a public room whose host asked for its own above `--min-host-turn-limit-ms` (the third socket's request below the floor is `turn_limit_refused` and its list names only the host's room, with the limit; both lobbies carry it); the same hand on `cards-leaky`; a server with `--origin` (a foreign `Origin` gets 403, the listed one and a program without one get in); a server started with `PORT=0` in its environment and no `--port` (the variable is read: it listens on a port of its own and takes a client); a plain `GET /healthz` over a raw socket gets 200 and `ok`, `GET /` gets 400; the log of a running server on a redirected stdout (a refused foreign `Origin`): the settings line and the refusal line must show up while it runs, and a long `--stats-interval-ms` keeps the output too small for a block buffer to give them away (the settings line names the interval); a public and a private `cards` room, a third socket lists them (`list`): only the public code is there, with host, `taken` and `seats`, `no-such-game` is `unknown_game`, the private code is on no wire of the browser, and it joins from the list and plays the hand to the end; SIGTERM with a client connected: the client is closed with 1001 `server_stopping` and, once it has left, the process exits 0; the grace is longer than the wait for the exit, so a server that sits it out fails (not on Windows). `accounts` (`BAGI_ROOMS_TICKET_SECRET` in the environment): two humans with tickets, the refusals of a second use and of a second seat, and nothing secret in the log of the ended server; its tickets come from `make_room_ticket` of `tools/web/serve.py`, so the page and the executable are held to each other without a second copy of the form.

With the probe (`BagiRoomClientProbe --url ws://127.0.0.1:<port> --game cards`, prints `PROBE OK finished version=<n>` and exits 0): the probe plays a hand to the end; the same against a server whose `--origin` names only a web page (the probe sends no `Origin`, so it gets in); and a server that is killed (no close frames) after the probe's `PROBE first view` line, slowed by `--computer-delay-ms` so the hand is still running: the probe must exit non-zero with `PROBE FAILED connection lost`, not on its own time limit (it ends on the first lost connection, it does not reconnect).

`records` and `trace` run outside the list of the others. `records` (SQLite in a temporary folder; skipped in a build without it) needs several servers over one file: a hand of two ticket users stored and shown, the record read after a restart, `delete_account`, `--delete-account`, a database that cannot be opened (the server starts, `storage_unavailable`), the start errors, and no secret, ticket, account id or database address in any output. `trace` is apart because a server that refuses a flag ends before it listens: the server (and the probe, when there is one) started with `--trace=<file>`. A build without the profiler must answer with the profiler's message (exit 1 for the server, 2 for the probe); a profile build must write, after SIGTERM, a file that parses, names the threads `Main` and `Room hub` (`Main` for the probe), holds `Room message` (`Client poll`) and leaves no zone open (on Windows the terminated server writes none, so only the probe's is checked). `probe-load`: `--clients 3 --messages 20` against a server with `--max-per-address 0` prints `PROBE LOAD OK` (the probe paces a client below the hub's rate bucket).

## The load

`load.py` is the manual run for numbers, not a test: `python3 tools/rooms/load.py --preset macos-profile [--clients 4] [--messages 40] [--out DIR] [--top 25]`. It starts the server (`RoomServer` of `smoke.py`, with `--max-per-address 0` and `--trace=<out>/server.json`), runs the probe in its load mode against its port (`--trace=<out>/probe.json`), ends the server with SIGTERM and prints `tools/perf/trace_summary.py` of both traces (on Windows of the probe's alone: the terminated server writes none). The server trace is what `websocket-frame-buffers` ranks (the `Room *` and `WS *` zones by time, allocation names and sizes with `ENGINE_PROFILER_ALLOC`), the probe's is the client's side of the same. The traces stay in `--out` (default `build/rooms-load/<time>/`). Exit code 0 done, 1 the probe failed or a trace is missing or empty, 77 skipped (no executable, or the server refused `--trace`: the build has no profiler). `tests/test_load.py` runs it against fakes of the server, the probe and the summary.

## The hostile client

`hostile.py` attacks the real executable with frames **written by hand** (it is the one place that does: `BagiControlClient` refuses to send an unmasked, oversized or fragmented frame, a byte at a time, or a handshake that never ends). The honest players, the judge and the server process are the ones of `smoke.py`; in each scenario a good table (`cards`, two humans and two computers, judged on every text) plays while the attack goes on, and at the end it must be finished with no error and no hidden card, the server must answer a new client and exit 0 on SIGTERM.

```bash
python3 tools/rooms/hostile.py --preset macos-debug          # or --exe <BagiRoomServer>; --list shows the scenarios
python3 tools/rooms/hostile.py --preset macos-debug --only address-cap --server-arg=--max-per-address --server-arg=0   # a limit switched off: the scenario has to fail
ctest --preset macos-debug -R BagiRoomServerHostile          # about 15 s; exit 77 (skipped) without the executable
```

Scenarios, each on a fresh server (`--port 0`): wrong seat numbers; wrong and malformed room codes; tokens (a third socket takes a seat over, a token with another room's code is `bad_token`); actions out of turn, stale, replayed, of another seat's card or of a card that never existed; frames (over the limit in one frame and in three fragments, a message at the limit, one byte per write, a ping between fragments, no mask, binary, a stray continuation, invalid UTF-8); stalled handshakes and 40 silent sockets cut by the deadline, a 100 KiB head; floods of `ping` and `create_room` closed with 1008, 100 sockets dropped; the per-address socket cap (a forged `X-Forwarded-For` changes nothing at hops 0); `--max-rooms-per-address 2`; guessing codes across reconnects (the address bucket, no oracle, a member's token still works); `--trusted-proxy-hops 1` (forwarded addresses do not limit each other, a forged left entry counts as the real one). `list-flood`: a flood of `list_rooms` is answered `rate_limited` with `ref: list_rooms` and then closed 1008 by the general bucket; 100 lists from fresh sockets and between wrong codes leave the failed-join limits as they were (the fifth wrong code still closes, the address budget of 10 is whole) and no private code is in any answer. `tests/test_hostile.py` covers the frame builder and the writers. The demo game's error text repeats a card id the player named: `scenario_actions` forgives exactly those ids.

## The Docker check

`docker_check.py` checks the image of `tools/rooms/Dockerfile` the way a platform runs it. **Manual**, not a ctest entry: a cold build takes minutes (a warm one, a minute); the Linux preset builds no tests, so this is also the only run of the server on Linux.

```bash
python3 tools/rooms/docker_check.py                       # from the engine root: builds the image bagi-room-server-check, runs, checks
python3 tools/rooms/docker_check.py --image bagi-room-server   # an image that exists: no build
python3 tools/rooms/docker_check.py --postgres            # the records over a real Postgres
python3 tools/rooms/docker_check.py --context . --dockerfile engine/tools/rooms/Dockerfile   # from a game's root
python3 -m unittest discover tools/rooms/tests            # the unit test: a fake runner, no docker
python -m pytest tools/web/tests tools/rooms/tests    # both folders in one run (each has a build_and_deploy.py; the tests load their own by path)
```

`--postgres` is the only run of the Postgres backend: the engine's server over a `postgres:17-alpine` container on a network of the check's own, and an image of `BagiRoomStoreCheck` built from the same Dockerfile (`--check-image` takes one that exists). The contract twice; a hand stored; the record after a restart of the server; the database stopped and started again (`storage_unavailable`, then the match arrives); the database paused (the server still stops, exit code 0, one write reported lost); nothing secret in any output. It plays `cards`, so a game's server image cannot take its place.

Without it the check runs the container with `PORT=9090`, `BAGI_ROOMS_TEST_APPS=1`, `BAGI_ROOMS_ORIGINS` and `BAGI_ROOMS_SHUTDOWN_GRACE_MS`, publishes the port on a free one of 127.0.0.1, and checks: the listening line for `PORT` and the settings line in `docker logs`; `/healthz`; the Origin rules; a `cards` room (`joined`); `docker stop` ends with exit code 0 and the connected client is closed with 1001. Exit codes as `smoke.py` (77: no `docker` or no daemon). In either mode what was started is removed and the images stay. It reuses `Human` and `http_get` of `smoke.py`; every `docker` call goes through `run_docker`, which the unit test replaces.

## The deploy without a build on Railway

`build_and_deploy.py` builds the server on this machine and uploads only the binary, so Railway compiles nothing (the build from source takes minutes and the upload of a whole checkout with its submodules is large). From the engine root or a game root (`--source-dir`, `--server-target`, `--preset` as for the Dockerfile):

```bash
python3 tools/rooms/build_and_deploy.py --dry-run                     # print the commands, run nothing
python3 tools/rooms/build_and_deploy.py --deploy --service bagi-rooms # build, stage build/rooms-deploy/, railway up
python3 engine/tools/rooms/build_and_deploy.py --server-target BagiMahjongServer --deploy --service <name>   # from a game
python3 -m unittest discover tools/rooms/tests                         # the unit test: a fake runner, no docker, no railway
```

It runs the `build` stage of `Dockerfile` (`docker build --platform linux/amd64 --target build`), takes `/out` out of it with `docker create` / `cp` / `rm`, and stages `app/` (the executable `room-server`, its notices and its shared libraries) beside `Dockerfile.prebuilt` copied as `Dockerfile` (debian-slim and the same system libraries); `railway up <stage> --path-as-root --service <name> --detach` uploads that folder only (a few MB). `--deploy` first needs a green full test run of HEAD of the source and a tree that is HEAD (`tools/alltests/CLAUDE.md`), checked before the Docker build; `--skip-alltests` deploys anyway and says so, `--dry-run` only reports it. `linux/amd64` is Railway's architecture: on an arm machine the compiler runs in emulation and is slow. Its model is `tools/web/build_and_deploy.py`; it reads and writes no secret (the Railway CLI has its own login or `RAILWAY_TOKEN`). **Manual:** the real build and deploy are not run by any test.

`Dockerfile.prebuilt` and the last stage of `Dockerfile` run the same binary the same way: change one, change the other (a test compares `WORKDIR`, `ENV`, `EXPOSE`, `USER`, `ENTRYPOINT` and the installed packages; the base image stays equal by hand). Both `Dockerfile` stage names (`build`) and `/out/room-server` are a contract with the script.

Both images hold `/app/THIRD_PARTY_NOTICES.txt`: the build stage takes `<server target>.notices.txt` (`be_add_headless_executable`, with the rows of a game's own table) into `/out` and fails without it, so a server target made another way writes that file itself. The Debian packages keep their licences under `/usr/share/doc`.

`Dockerfile.dockerignore` keeps secrets (`.env*`, signing keys) out of the context at every depth: `COPY . /src` takes whatever else a checkout holds, so a new kind of secret file gets a line there and in `tests/test_dockerignore.py`. The test certificates of `tests/` go out with them; the server's preset builds no tests.

## The judge

A card id is `c<digit>_<digit>`, a whole token. A message to the client of seat S may name `c<S>_*` and the ids in its own `view.table`; any other id is a leak. A player's name (`lobby.seats[].name`, `rooms[].host`) is not judged: the player chooses it. Every text the client receives goes through it, a `rooms` answer too (it names no card; the scenarios also look for the private room's code in it). The rule is also in `tests/BECore/Rooms/WireJudge.h`: **change both together**. The `cards-leaky` hand is the negative control: the smoke test fails when the judge finds nothing there. Binary and masked frames are not checked here (the gtest scenarios do).
