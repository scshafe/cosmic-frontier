# 0002: netplay-kit is pinned by commit; only its transport is used for now

Status: accepted, 2026-12-12 (milestone 2).

## Context

The design (`docs/design.md`, decision 7, answered "C") uses netplay-kit for the
connection (transport) now and for its lobby, game server hosting and deploy at
milestone 5, once netplay-kit can host a match that is not a rollback match.
The server-owned netcode itself is built here first, in code that knows
nothing of this game (`include/cosmic_frontier/net/`), and moves to netplay-kit
once it has settled.

## Decision

- netplay-kit comes in with CMake `FetchContent` (`cmake/NetplayKit.cmake`) as
  the GitHub archive of one commit, checked against its SHA-256. Bumped in a
  PR of its own, commit and hash together.
  - `74fded0c8a751884cbec64b82a994259d5be94ee` (main, 2026-12-07, "Merge #28"),
    archive hash `26aa889de612b0303569f2fdf44cac289ddb5a33c4e9822009858e844185d757`:
    milestones 2 to 5's scoring.
  - Now `6fb5f63b664e16bfdc6fb47a0a75fd32fdcc5228` (main, 2026-12-12, "Merge #31:
    Game server: host any match behind HostedMatch, up to 64 seats, wake on
    time"), archive hash
    `19a5485ff87863a435085120912fb61a9729a8be29e601e0d0e1adde1e2efb3f`: what
    request 0001 (`docs/requests/`) asked for, for the lobby part of
    milestone 5. The transport is unchanged between the two.
- Its own CMake project is not built here (it builds the lobby, examples and
  tests). This repository compiles `src/transport/*.cpp` into a static library
  `npk_transport`, as ledgefall compiles its client side. The sources are found
  by directory, so a pin bump needs no edit unless netplay-kit moves them.
- Only the server, the bot and the tests link `npk_transport`, through
  `cosmic_frontier_host` (`include/cosmic_frontier/host.hpp`). The simulation
  core does not.
- A change that belongs in netplay-kit is asked for there, through the owner
  session, never patched here.

## Consequences

- The transport's behaviour is netplay-kit's. Measured at milestone 2: it sends
  a packet that carries only an acknowledgement whenever it is updated with
  something unacknowledged, so the server sends about 90 packets a second to
  each player where the game sends 30 updates. The hosts update the transport
  only at step times and, on the client, right after queuing an input (so
  acks ride on inputs: 60 packets a second up). The rest needs delayed or
  piggybacked acks in netplay-kit; see `docs/design.md`, "What I need from the
  owner session".
- The macOS client will compile the same transport sources at its own
  deployment floor; netplay-kit's JSON and HTTP (which need macOS 26 for
  `std::from_chars` on doubles) are not part of it.
