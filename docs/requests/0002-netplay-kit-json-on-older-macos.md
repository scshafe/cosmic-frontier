# Request 0002 to netplay-kit: its JSON code builds for macOS below 26

Status: **done**, netplay-kit #33 (merge `c3ebc2afc776`, 2026-12-13; its
issue #32 closed): doubles are read with a C-locale `strtod`, and its CI
builds at a low macOS target. Pinned here since. Built as asked.

Was: a draft, for the owner session to take to netplay-kit's agent. Written
against netplay-kit `6fb5f63b664e16bfdc6fb47a0a75fd32fdcc5228` (its `main` on
2026-12-12), the commit this repository pins.

## In short

`src/json/json.cpp` does not compile for a macOS app whose deployment target
is below macOS 26. cosmic-frontier's Mac app (floor: macOS 14) needs to read
the lobby's JSON (the room list, a room, `/me`) to join matches through the
lobby. The ask: make `json.cpp` build and behave the same at older macOS
deployment targets, and keep it so with a macOS build in netplay-kit's CI at
a lower target.

## What happens

Built with `CMAKE_OSX_DEPLOYMENT_TARGET=14.0` on GitHub's `macos-26-arm64`
runner (Apple clang, the macOS 26 SDK), cosmic-frontier CI run for PR #13:

```
build/_deps/netplay_kit-src/src/json/json.cpp:315:19: error: 'from_chars' is unavailable: introduced in macOS 26.0
```

Line 315 is the floating-point `std::from_chars` in the number parser:

```cpp
    double d;
    auto r = std::from_chars(b, e, d);
```

Apple's libc++ ships floating-point `from_chars` in its dylib only from
macOS 26, and marks it unavailable below that. The integer overload (line 308)
is fine.

ledgefall does not hit this because its app reads JSON in Swift and compiles
only netplay-kit's transport and sessions. Nothing else in netplay-kit's
player-side code (`src/session/messages.cpp`, `src/transport/`) uses
`<charconv>` for doubles.

## To reproduce

On a Mac (or a macOS runner) with the macOS 26 SDK:

```sh
c++ -std=c++20 -mmacosx-version-min=14.0 -I include -c src/json/json.cpp
```

## What we would expect

- `json.cpp` compiles at deployment targets below macOS 26 (13 and 14 at
  least), and a number like `1.5` or `-2e3` parses to the same `double` as it
  does now, on every platform.
- One way, for the reviewer (not a requirement): the floating-point branch
  with `strtod` under a "C" locale, or `strtod_l` with a C locale object, or
  a narrow `#if` on the platform's availability so only older macOS takes the
  fallback. The lobby's own messages carry only integers, strings and
  booleans, but the parser must still read any valid JSON number.
- A macOS job in netplay-kit's CI that builds the library at a lower
  deployment target (for example `-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0`), so it
  stays buildable for apps.

## What cosmic-frontier does meanwhile

The lobby's parts (`cf_gameserver`, `npk_lobby`, the lobby client used by
`cf_bot` and the tests) build on Linux only (`CF_BUILD_LOBBY`, off on macOS).
The game itself, the app and everything else still build and are tested on
both. Once this lands and is pinned, the app gets its lobby screens, using
the same lobby client.
