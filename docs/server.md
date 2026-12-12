# Running the game server

`cf_server` hosts one match on one UDP port. Players connect by address and
present the match token. (The lobby, with a token per seat, comes with
milestone 5.)

## The image

```sh
docker build -t cosmic-frontier-server .
docker run -e CF_MATCH_TOKEN=<token> -p 7777:7777/udp cosmic-frontier-server
```

- **Port:** UDP 7777 inside the container. Players need to reach it over UDP.
- **Health:** `GET /healthz` on TCP 127.0.0.1:8080 inside the container
  answers `{"status":"ok","players":..,"bots":..,"seats":..,"phase":..,"steps":..}`
  (`phase` is `waiting`, `playing` or `ended`); anything else
  is 404. It is answered by the game loop itself, so a stalled loop fails it.
  The deploy probes it through `tailscale serve` (`deploy/stack/`).
- **Secret:** `CF_MATCH_TOKEN`, either 32 hex digits (16 random bytes, for
  example `od -An -N16 -tx1 /dev/urandom | tr -d ' \n'`) or 43 characters of
  unpadded base64url (32 random bytes, the form the deploy host generates). It
  is read from the environment only and never logged; the server refuses to
  start without it. Players type the same text into the app.
  Everyone in the match uses the same token for now, so it is shared with the
  players and should be changed when the group changes.
- **Options** (the image's default is the first level, 8 seats and bots
  filling them): `--port`, `--level PATH`, `--seats N` (1 to 64), `--fill N`
  (while anyone plays, the server's bots fill the match up to N players; a
  person who joins takes a bot's seat; 0, no bots, unless set; the image sets
  8), `--score-limit N` (take-downs to win, default 15, 0 for none),
  `--time-limit SECONDS` (default 600, 0 for none), `--ipv6` (bind `::`
  instead of `0.0.0.0`), `--health-port N` (the image sets 8080).
- **The match:** it waits until two players (people or bots) are in; then
  first to the score limit, or the most take-downs when the time runs out,
  wins; then 15 seconds of end screen and the next match. With fewer than two
  it waits again.
- **Runs as** nobody (65534), on `debian:trixie-slim`, about 120 MB.
- **CPU:** Jolt is built for x86-64 with AVX2. At 8 players a step takes about
  25 µs of 16.7 ms; the process is single-threaded and sleeps between steps.
- **Logs:** one line a minute: players, bots, matches ended, bytes per player per second each way,
  time per step, missing inputs, malformed messages, refused joins.

## Trying it with bots

```sh
docker build --target bot -t cosmic-frontier-bot .
docker run --rm -e CF_MATCH_TOKEN=<the same> cosmic-frontier-bot --server <host>:7777 --bots 3 --seconds 30
```

Each bot prints whether it played, its updates, corrections and round trip.
The round trip shown includes up to one step (16.7 ms) of holding at each end,
because both sides work in steps.

## On the tailnet

`deploy/stack/README.md`: the stack (a Tailscale sidecar and the server in its
network namespace, UDP 7777 on the node `cosmic-frontier`), deployed by the
runner lane on a merge to `main`.
