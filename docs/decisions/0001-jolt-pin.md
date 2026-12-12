# 0001: Jolt Physics is pinned by commit and built for cross-platform determinism

Status: accepted, 2026-12-12 (milestone 1; the design was accepted by the owner
the same day).

## Context

The design (`docs/design.md`, "Physics") uses Jolt Physics for player movement
(`CharacterVirtual`) and, later, line checks for shots and moving objects. The
server is Linux on x86_64, the client is macOS on arm64. The client predicts
its own player with the same code as the server, so the closer the two agree,
the fewer corrections a player sees; the CI golden-hash test needs them to
agree exactly.

## Decision

- Jolt comes in with CMake `FetchContent` (`cmake/Jolt.cmake`) as the GitHub
  archive of one commit, checked against its SHA-256:
  `cf16769bb0ede9c45d57d06068ff0689e9702f5c` (tag `v5.7.0`, 2026-11-14),
  archive hash `4a6b3fed152fd0fa3d9a855f0e8ed06e74ecd5fa1021ae2e1fc3249c30d769bd`.
  It is bumped in a PR of its own that changes the commit and the hash
  together and updates the golden hashes if movement changes.
- `CROSS_PLATFORM_DETERMINISTIC` is on (about 8% slower, per Jolt's
  documentation) and `DOUBLE_PRECISION` off, the same on every platform. Jolt
  then compiles itself with `-ffp-contract=off` and no FMA.
- Our simulation code follows Jolt's rules for determinism: it is compiled
  with `-ffp-contract=off` (and `-ffp-model=precise` with Clang), uses Jolt's
  `Sin`, `Cos` and `ATan2` rather than the standard library's, changes the
  physics world in a fixed order (level boxes in file order, players in seat
  order), and gives each `CharacterVirtual` an explicit `CharacterID` (seat + 1)
  so ids do not depend on what else a process created.
- Only the library is built: no samples, tests, viewer, debug renderer,
  profiler, object stream, install rules or GPU compute back ends; Jolt's own
  `-Werror` is off so a newer compiler's warnings cannot break our build. Its
  headers are `SYSTEM` includes and do not appear in our public headers
  (`World` hides them).
- Jolt's x86 build uses AVX2 and related instructions by default. The server
  image therefore needs a CPU with AVX2 (any x86 server from the last decade).

## Why the archive and not a git clone

`URL` plus `URL_HASH` downloads about 19 MB once and fails loudly if the bytes
ever differ; a `GIT_TAG` at a SHA clones the whole history. If GitHub ever
regenerates its archives and the hash stops matching, the fix is to switch to
`GIT_REPOSITORY` with `GIT_TAG <the same commit>`, in a PR of its own.

## Consequences

- `tests/determinism_test.cpp` checks a scripted 8-player run against
  `tests/golden/box_room_hashes.txt` on Linux and macOS in CI. Local runs with
  GCC 16 (Debug and Release) and Clang 23 (Release) on x86_64 agree.
- A change to movement numbers changes the golden file, on purpose and in the
  same PR (`CF_UPDATE_GOLDEN=1 ./build/cf_determinism_test`).
