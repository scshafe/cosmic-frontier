# The cosmic-frontier stack

The game server, `cf_server`, behind one Tailscale node `cosmic-frontier`, on the PC. It reaches
production through the runner lane (`dev.toml [deploy]`, `.github/workflows/deploy.yml`;
scshafe/infra `docs/platform/agent-deploy.md`): a merge to `main` is verified on a GitHub-hosted
runner, then deployed by this repository's self-hosted runner (label `cosmic-frontier-prod`)
through the host's entrypoint. The host's allowances are infra's `stacks/cosmic-frontier/host.conf`.

- Game: UDP 7777 on the node's tailnet address. Players type `cosmic-frontier.<tailnet>.ts.net:7777`
  (or the node's tailnet address and `:7777`) and the match token into the Mac app.
- Health: `https://cosmic-frontier.<tailnet>/healthz` (tailnet only; never Funnel), answered by the
  game loop.

```
 player's Mac ---UDP 7777 on the node's tailnet address-----------------> cf_server :7777
                                       (one network namespace: the sidecar's)
 deploy probe ---HTTPS (tailscale serve, serve.json)---> 127.0.0.1:8080 --> cf_server /healthz
```

- `ts-cosmic-frontier`: the Tailscale sidecar (userspace mode), image pinned by digest (v1.102.5,
  the version netplay-kit measured the UDP path with, and ledgefall runs).
- `cosmic-frontier`: the server image (`../../Dockerfile`, stage `server`: `cf_server` and the
  levels, uid 65534, read-only, no capabilities). It runs in the sidecar's network namespace, so
  the sidecar forwards inbound UDP 7777 to it. Nothing is published on the host. **This container,
  named `cosmic-frontier`, carries the image tag: it is the live-commit container** (no
  `--app-container` needed at registration).
- `serve.json` proxies HTTPS on the node's name to `127.0.0.1:8080`, where `cf_server` answers
  only `GET /healthz` (`{"status":"ok","players":..,"seats":..,"steps":..}`) and 404 to anything
  else.

## What the host has

1. **A stack and a node**: stack `cosmic-frontier`, tailnet node `cosmic-frontier` (the names in
   `compose.yaml`; change them together), `door = "none"` (no sign-in: whoever is on the tailnet
   or has the node shared can reach it, and the match token decides who plays). One `egress`
   bridge, for the sidecar only.
2. **`stacks/cosmic-frontier/host.conf`** in infra: nothing beyond the sidecar defaults: no host
   paths, no loopback ports, no groups. State is `./state/tailscale` only; there is no app data to
   back up (the match lives in memory; a restart ends it and players reconnect).
3. **UDP 7777 inbound** on the node's tailnet address, for the players. With the tailnet policy
   on allow-all it needs nothing; when the policy is narrowed it needs a grant for the players, for
   example `{src: [<players>], dst: ["tag:cosmic-frontier"], ip: ["udp:7777"]}`. TCP 443 on the node
   is `tailscale serve`'s, as for any stack.
4. **Secrets and values by name** (`.env.example`, `stack.toml [env]`; the agent has none and puts
   none in a file; the owner places them in the host's `/srv/stacks/cosmic-frontier/.env`):
   - `CF_MATCH_TOKEN`: generated. `cf_server` takes the host's generated form (43 characters of
     unpadded base64url) and also 32 hex digits. It is read from the environment only, compared in
     constant time and never logged. Players type the same text into the app, so it is shared
     with them; regenerate it when the group changes.
   - `TS_AUTHKEY`: the sidecar's one-time key, first start only (owner).
   - `COSMIC_FRONTIER_IMAGE`: the pin the deploy writes.
5. **The image build** (`docker build --target server .` from the repository root) needs the runner
   to reach GitHub (CMake fetches Jolt Physics and netplay-kit at their pinned commits, by archive
   and SHA-256) and Debian's package mirror. The base images are pinned by digest. Jolt is built for
   x86-64 with AVX2: the PC needs an AVX2 CPU.
6. **Health**: `stack.toml` probes `/healthz` through the node's name; the compose healthcheck asks
   the same path inside the namespace with bash's `/dev/tcp` (the image has no curl), and
   `scripts/image-e2e` runs that exact command against the image in CI.
7. **The runner lane**: `dev.toml [deploy]` and `.github/workflows/deploy.yml` (rendered by
   `dev adopt --add-missing --lane runner --stack cosmic-frontier --host pc --layout app
   --node cosmic-frontier --door none --verify-on hosted`), the self-hosted runner registered on the
   PC for this repository with the label `cosmic-frontier-prod`, and the tailnet tag
   `tag:cosmic-frontier` (infra `tailnet/policy.hujson`) on the sidecar's auth key.

## Known limits

- One match per server, with one token shared by everyone in it, until the lobby (milestone 5).
- Under userspace Tailscale a tailnet peer reaches every port listening in the namespace: 7777
  (the game, which needs the token) and 8080 (health counters, nothing secret).
- A restart (every deploy) ends the match in progress; the app says the connection was lost and
  the players reconnect.

## Checking it

```sh
python3 /usr/local/lib/scshafe/dev/current/scshafe_dev/vendor/stack_validate.py --stack cosmic-frontier \
    --node cosmic-frontier --door none --compose deploy/stack/compose.yaml --serve deploy/stack/serve.json \
    --stack-toml deploy/stack/stack.toml --no-interpolate      # ok (2 services)
./scripts/image-e2e      # the image as the stack runs it: health command, then 3 bots over UDP
./scripts/verify         # includes scripts/e2e: the executables on loopback, health included
```
