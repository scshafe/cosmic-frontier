# The cosmic-frontier stack

netplay-kit's lobby (with the home page) and the game server, `cf_gameserver`, behind one
Tailscale node `cosmic-frontier`, on the PC, as ledgefall's stack. It reaches production through
the runner lane (`dev.toml [deploy]`, `.github/workflows/deploy.yml`; scshafe/infra
`docs/platform/agent-deploy.md`): a merge to `main` is verified on a GitHub-hosted runner, then
deployed by this repository's self-hosted runner (label `cosmic-frontier-prod`) through the host's
entrypoint. The host's allowances are infra's `stacks/cosmic-frontier/host.conf`.

- Lobby and home page: `https://cosmic-frontier.<tailnet>.ts.net/` (TCP 443, tailnet only; never
  Funnel). Players open or pick a room, take a seat and say ready; the lobby gives each a seat token
  and the game server's address.
- Game: UDP 7777 on the node's tailnet address; the lobby tells players' apps
  `cosmic-frontier.<tailnet>.ts.net:7777` (`NPK_PUBLIC_UDP`).
- Health: `/api/status` on the same name (the lobby's; the game server's healthcheck asks it
  whether the game server is registered).

```
 player (app or browser) --HTTPS 443 (tailscale serve, serve.json)--> 127.0.0.1:8080 --> lobby
 player's app ------------UDP 7777 on the node's tailnet address-----------------------> cf_gameserver
                                       lobby <--127.0.0.1:9000, control secret--> cf_gameserver
                                       (one network namespace: the sidecar's)
```

- `ts-cosmic-frontier`: the Tailscale sidecar (userspace mode), image pinned by digest (v1.102.5,
  the version netplay-kit measured the UDP path with, and ledgefall runs).
- One image (`../../Dockerfile`, stage `stack`, its last: `/npk-lobby` from netplay-kit's pinned
  commit, `/cf-gameserver`, the levels, `site.json`; uid 65534), two services, each read-only with
  no capabilities, in the sidecar's network namespace. Nothing is published on the host.
  - `lobby` (container `cosmic-frontier-lobby`): HTTP on 127.0.0.1:8080, which `serve.json`
    proxies from HTTPS on the node's name. Rooms of up to 64 seats (`NPK_MAX_SEATS`); the home
    page's text is `../../site/site.json`.
  - `cosmic-frontier` (container `cosmic-frontier`): `cf_gameserver`, registered with the lobby
    over 127.0.0.1:9000, up to 8 matches at once (`NPK_MAX_MATCHES`). **This container, named
    `cosmic-frontier`, carries the image tag: it is the live-commit container** (no
    `--app-container` needed at registration).

## What the host has

1. **A stack and a node**: stack `cosmic-frontier`, tailnet node `cosmic-frontier` (the names in
   `compose.yaml`; change them together), `door = "none"` (no sign-in: whoever is on the tailnet
   or has the node shared can reach it, and the match token decides who plays). One `egress`
   bridge, for the sidecar only.
2. **`stacks/cosmic-frontier/host.conf`** in infra: nothing beyond the sidecar defaults: no host
   paths, no loopback ports, no groups. State is `./state/tailscale` only; there is no app data to
   back up (the match lives in memory; a restart ends it and players reconnect).
3. **UDP 7777 and TCP 443 inbound** on the node, for the players: the game, and the lobby and
   home page through `tailscale serve`. With the policy narrowed it needs a grant for the players,
   for example `{src: [<players>], dst: ["tag:cosmic-frontier"], ip: ["udp:7777", "tcp:443"]}`.
4. **Secrets and values by name** (`.env.example`, `stack.toml [env]`; the agent has none and puts
   none in a file; the owner places them in the host's `/srv/stacks/cosmic-frontier/.env`):
   - `NPK_CONTROL_SECRET`: generated. The lobby and the game server share it for the control calls
     between them (room assignment, results); players never see it.
   - `NPK_PUBLIC_UDP`: `cosmic-frontier.<tailnet>.ts.net:7777`, what the lobby tells players'
     apps to connect to (owner). Seat tokens, one per seat per match, come from the lobby; there
     is no shared match token.
   - `TS_AUTHKEY`: the sidecar's one-time key, first start only (owner).
   - `COSMIC_FRONTIER_IMAGE`: the pin the deploy writes.
5. **The image build** (`docker build .` from the repository root: the last stage, `stack`) needs the runner
   to reach GitHub (CMake fetches Jolt Physics and netplay-kit at their pinned commits, by archive
   and SHA-256) and Debian's package mirror. The base images are pinned by digest. Jolt is built for
   x86-64 with AVX2: the PC needs an AVX2 CPU.
6. **Health**: `stack.toml` probes `/api/status` through the node's name. The compose healthchecks
   ask the same path inside the namespace with bash's `/dev/tcp` (the image has no curl): the
   lobby's for a 200, the game server's for `"game_servers"` of 1 or more (registered).
   `scripts/image-e2e` runs those exact commands against the image in CI, then plays bots through
   the lobby to a finished room.
7. **The runner lane**: `dev.toml [deploy]` and `.github/workflows/deploy.yml` (rendered by
   `dev adopt --add-missing --lane runner --stack cosmic-frontier --host pc --layout app
   --node cosmic-frontier --door none --verify-on hosted`), the self-hosted runner registered on the
   PC for this repository with the label `cosmic-frontier-prod`, and the tailnet tag
   `tag:cosmic-frontier` (infra `tailnet/policy.hujson`) on the sidecar's auth key.

## Known limits

- Under userspace Tailscale a tailnet peer reaches every port listening in the namespace. The
  lobby and the control port bind 127.0.0.1; UDP 7777 lets a player into a match only with the
  seat token the lobby gave them.
- A restart (every deploy) ends the rooms and matches in progress (they live in memory); players
  open a new room.
- `cf_server` (one endless match, a shared token, no lobby) is no longer deployed; its image
  stage (`--target server`) stays for trying the game without a lobby.

## Checking it

```sh
python3 /usr/local/lib/scshafe/dev/current/scshafe_dev/vendor/stack_validate.py --stack cosmic-frontier \
    --node cosmic-frontier --door none --compose deploy/stack/compose.yaml --serve deploy/stack/serve.json \
    --stack-toml deploy/stack/stack.toml --no-interpolate      # ok (3 services)
./scripts/image-e2e      # the stack image as compose runs it: health commands, bots through the lobby
./scripts/verify         # includes scripts/e2e: the executables on loopback, health included
```
