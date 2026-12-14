# cosmic-frontier

A 3D first-person shooter played online with friends: a macOS client and a
Linux game server, on custom C++ technology, with bandwidth and server work
per player kept small so the player count can grow.

It is early: the design is accepted; players walk and shoot in a box level on
Jolt Physics, and the netcode (prediction, delta-coded updates,
interpolation, shots judged where the shooter saw the target) runs on
netplay-kit's transport, served by `cf_server` (a Docker image) and played by
bots. The macOS app (window, Metal, mouse and keyboard, sound) is built and
waits for the server on the tailnet to try it against.

- Brief: [docs/brief.md](docs/brief.md). Design: [docs/design.md](docs/design.md).
- Planned on [netplay-kit](https://github.com/scshafe/netplay-kit) (the
  networking framework) and [Jolt Physics](https://github.com/jrouwe/JoltPhysics).
- C++20, CMake.

## Build and test

```sh
./scripts/verify      # configure, build and run the tests (CMake + CTest)
./scripts/bench       # bytes per player and server time per step, 8 and 64 bots, against bench/baseline.json
```

## The server

`docs/server.md`: the image, its port, its one secret and how to try it with bots.

## The macOS app

Built by CMake on macOS as `build/CosmicFrontier.app` (macOS 14 or later):

```sh
./scripts/verify
open build/CosmicFrontier.app
```

It opens on the lobby: type the lobby's address
(`cosmic-frontier.<tailnet>.ts.net`) and your name, then open a room (New
Room: seats for people, bots, take-downs to win, minutes) or pick one and
Join. Tick Ready; when everyone has, the match starts in the game window,
and after it the lobby comes back. Click in the game window to aim with the
mouse, Esc to let go of it; WASD or the arrow keys move, Space jumps, Shift
boosts (the jetpack: 1.5 s of fuel, the blue bar, refilling on the ground),
the left mouse button fires, Tab shows the scoreboard, Cmd-Q quits.
Walk over the glowing pickup on the raised floor to add plasma. Press **2**
for plasma or **1** for the rifle. The brackets show which is selected.
Plasma lasts until you go down; the pickup returns after 15 seconds.

File > Connect to a Server Directly (Cmd-D) asks instead for a `cf_server`'s
address (`host:7777`) and match token; setting `CF_SERVER` and
`CF_MATCH_TOKEN` goes straight there (run the executable inside the bundle).

## License

MIT (`LICENSE`).
