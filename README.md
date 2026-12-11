# cosmic-frontier

A 3D first-person shooter played online with friends: a macOS client and a
Linux game server, on custom C++ technology, with bandwidth and server work
per player kept small so the player count can grow.

It is at the start: a brief, a build skeleton and a proposed design.

- Brief: [docs/brief.md](docs/brief.md). Design (proposed): [docs/design.md](docs/design.md).
- Planned on [netplay-kit](https://github.com/scshafe/netplay-kit) (the
  networking framework) and [Jolt Physics](https://github.com/jrouwe/JoltPhysics).
- C++20, CMake.

## Build and test

```sh
./scripts/verify      # configure, build and run the tests (CMake + CTest)
```

## License

MIT (`LICENSE`).
