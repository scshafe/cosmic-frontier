# cosmic-frontier agent notes

- A 3D first-person shooter played online: a macOS client, a Linux game
  server, up to 8 players a match to begin with, built on the owner's own
  C++ technology with efficiency as a design constraint. `docs/brief.md` is
  fixed; `docs/design.md` is the designer's, kept in step with the code.

## Start here

- The first PR is `docs/design.md`, with an "Owner decisions" section:
  lettered options, your pick and the reason for each. Cover the brief's
  "Not decided" list and its "What it must get right" points. Open the PR and
  stop: build nothing past the skeleton, and do not merge it, until the owner
  accepts the design. The owner session brings his answers.
- The owner directs and does not read code. Write for him in plain words:
  what a choice changes in the game, what it costs, what you recommend.

## Rules

- The server owns the match. Clients send inputs and are never trusted with
  an outcome.
- Physics is [Jolt Physics](https://github.com/jrouwe/JoltPhysics) and the
  networking is [netplay-kit](https://github.com/scshafe/netplay-kit), both
  pulled in with CMake `FetchContent` at pinned commits. A change that belongs
  in netplay-kit is a PR there, not a patch here: say what you need in your
  PR or an issue and the owner session takes it to that project's agent.
- The simulation is shared C++ that builds and is tested on Linux and macOS.
  The macOS-only client parts (window, rendering, input, audio) build only on
  macOS: CI's macos job and the owner's Mac. This PC has no Swift or Metal.
  Say in the PR what you could not build or see.
- Efficiency is measured: bytes per player per second and server time per
  tick, by headless bots in CI. Report a change to either in the PR.
- Original work only: no assets, levels, names or characters from an existing
  game. No outside asset generators or paid services without asking.
- No hostnames, addresses or tailnet name in the repository, its issues or
  its CI logs: use `<tailnet>`.
- Deploying, tailnet nodes, node shares and runner registration are the owner
  session's work: put what you need in the PR and ask.
- Public, MIT. CI runs on GitHub: wait for it before merging.

<!-- scshafe-dev:begin landing -->
## Verify and landing

Managed by scshafe-dev: `dev adopt` and `dev update` refresh this section from `dev.toml`; change `dev.toml`, not these lines.

Before finishing, both of these must pass:

```sh
./scripts/verify
dev check .
```

How a change lands:

1. Work on a branch and open a PR.
2. Run the two commands above. If the repository is private, GitHub Actions does not run for it: verify locally and say in the PR what you ran. If it is public, wait for CI to be green.
3. Merge your own PR with a merge commit, one change at a time: `gh pr merge <N> --merge --subject "Merge #<N>: <title>"`. Never squash or rebase (both are off on the repository), and pass `--subject`: `gh pr merge` does not make the `Merge #N: <title>` subject by itself.

The project's agent may merge its own PR and push `main`; there is no approval gate.

Merging deploys to production ([deploy] lane `runner`: `.github/workflows/deploy.yml` verifies on a GitHub-hosted runner, deploys through the host entrypoint on the `cosmic-frontier-prod` self-hosted runner, then checks health).
Watch the run yourself with `gh run list -w deploy`, `gh run watch <id>` and `gh run view <id> --log` (a public repository's deploy log is a summary only); say in your reply what the run did, naming the merge commit.
Roll back by merging a `git revert`, or by dispatching `deploy.yml` with `sha=<older commit on main>` and `allow_rollback=true` (`gh workflow run deploy.yml -f sha=<sha> -f allow_rollback=true`).
<!-- scshafe-dev:end landing -->
