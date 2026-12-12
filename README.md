# cosmic-frontier

A 3D first-person shooter played online with friends: a macOS client and a
Linux game server, on custom C++ technology, with bandwidth and server work
per player kept small so the player count can grow.

It is early: the design is accepted and milestone 1 (players walking in a
box level, headless, on Jolt Physics) is built. No network or window yet.

- Brief: [docs/brief.md](docs/brief.md). Design: [docs/design.md](docs/design.md).
- Planned on [netplay-kit](https://github.com/scshafe/netplay-kit) (the
  networking framework) and [Jolt Physics](https://github.com/jrouwe/JoltPhysics).
- C++20, CMake.

## Build and test

```sh
./scripts/verify      # configure, build and run the tests (CMake + CTest)
./build/cf_step_bench 8 64   # server time per step for 8 and 64 bots
```

## License

MIT (`LICENSE`).
