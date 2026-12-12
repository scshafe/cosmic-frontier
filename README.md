# cosmic-frontier

A 3D first-person shooter played online with friends: a macOS client and a
Linux game server, on custom C++ technology, with bandwidth and server work
per player kept small so the player count can grow.

It is early: the design is accepted; players walk in a box level on Jolt
Physics, and the netcode (prediction, delta-coded updates, interpolation) runs
headless on netplay-kit's transport with bots. No window yet.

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

## License

MIT (`LICENSE`).
