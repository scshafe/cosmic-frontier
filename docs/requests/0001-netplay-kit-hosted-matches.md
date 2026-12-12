# Request 0001 to netplay-kit: host a match that is not a rollback match

Status: **done**, netplay-kit #31 (merge `6fb5f63b664e`, 2026-12-12; its
issue #30, decision 0008), pinned here since. Written against netplay-kit
`74fded0c8a751884cbec64b82a994259d5be94ee` (its `main` on 2026-12-12) for the
owner session to take to netplay-kit's agent (cosmic-frontier decision 7,
"C: split").

## What was built, against what was asked

| Asked | Built in netplay-kit #31 |
| --- | --- |
| 1. A `HostedMatch` interface with these calls, a `MatchFactory` beside `SimulationFactory`, exactly one set, `run(MatchFactory)` | As asked (`include/npk/gameserver/hosted_match.hpp`); `create()` refuses both or neither; the rollback match behind a `RollbackMatch` adapter, ledgefall unchanged |
| Joining a running match is the match's answer | As asked: the server no longer refuses a join after the start; the rollback adapter keeps its refusal |
| 2. Up to 64 seats, `NPK_MAX_SEATS` in the game server and the lobby | As asked: `GameServerConfig::max_seats` (default 16, at most 64), `NPK_MAX_SEATS` in both |
| 3. The loop wakes when the match needs it | As asked: `HostedMatch::next_wake()`, `GameServer::next_wake()`; the loop waits until then, at most 2 ms. A wake under a millisecond away polls (the socket waits in whole ms) |
| Not asked (side note): delayed acknowledgements | Not built. With the game server, the transport is updated whenever a packet arrives, so acknowledgement-only packets go out as before; cf_server's own host avoided them by updating only at step times. Measured in the milestone 5 lobby PR |

Nothing in it differs from the request.

## In short

cosmic-frontier wants to use netplay-kit's lobby, home page, game server and
deploy exactly as ledgefall does: rooms, seats, ready, tokens per seat, `Join`
over UDP, heartbeats, results. The one thing in the way is that
`npk::gameserver::GameServer` can only run a `session::Match` (the rollback
lockstep host) around a `session::Simulation`. cosmic-frontier's match is
server-authoritative instead: the server owns the world, clients send inputs
and receive per-client snapshot updates. It needs nothing from the rollback
code, only the hosting around it.

So the request is:

1. **A second kind of match the game server can host**, behind a small
   interface, chosen by the game at start-up. The rollback match becomes one
   implementation of it, and nothing changes for ledgefall.
2. **More than 16 seats** in a room, up to 64, set by configuration in both the
   game server and the lobby (cosmic-frontier's decision 11 aims at about 64
   players; its matches start at 8).
3. **The loop wakes when the match needs it**, not only every 2 ms, so a match
   stepping 60 times a second steps on time.

Nothing else: rooms, tokens, `Join`, the control API, heartbeats, the result
post, limits and the home page stay as they are. The snapshot, prediction and
hit-rewind code stays in cosmic-frontier until it settles (decision 7), and is
not part of this request.

## 1. A hosted match interface

### What exists

`GameServer` (`include/npk/gameserver/game_server.hpp`) keeps, per room, a
`Simulation` (from `GameServerConfig::factory`) and a `session::Match` built
around it. It calls the match for exactly these things, all from
`src/gameserver/game_server.cpp`:

| GameServer does | through |
| --- | --- |
| seat a connection that sent a good `Join` for seat i | `match->seat_connected(i)`, `match->add_player(id, i)` |
| a seated connection is gone | `match->remove_player(id)` |
| a message from a seated connection | `match->on_message(id, message)` |
| every loop | `match->update(now)`, then `match->done()` to let go of the room |
| the result for the lobby | `match->end()` (outcome), `match->next_frame()` (frames), `match->players()`, `match->seat_bound(i)` (joined), `sim->result_json()` |
| sending | the match calls `MatchIo` (`send_unreliable`, `send_reliable`, `disconnect`) |

That set is already the whole contract. The request is to name it.

### What we ask for

A new header, for example `include/npk/gameserver/hosted_match.hpp`:

```cpp
namespace npk::gameserver {

// One match hosted by a GameServer. The server handles rooms, tokens, Join,
// heartbeats and results; the match handles everything after a player is seated.
class HostedMatch {
 public:
  enum class End : std::uint8_t { None, Completed, Abandoned, NoShow, TimedOut };  // as session::Match::End

  virtual ~HostedMatch() = default;

  // A connection proved seat `seat` with that seat's token. False to refuse
  // (the server counts it as a failed join). The server never seats two
  // connections in one seat at once (it asks seat_connected first).
  virtual bool add_player(transport::ConnectionId id, std::size_t seat) = 0;
  virtual bool seat_connected(std::size_t seat) const = 0;
  virtual void remove_player(transport::ConnectionId id) = 0;
  virtual void on_message(transport::ConnectionId id, const transport::Message& m) = 0;

  virtual void update(transport::Micros now) = 0;
  // The latest time the server should call update() again (it may call sooner).
  // Default: no preference (the loop's own tick).
  virtual std::optional<transport::Micros> next_wake() const { return std::nullopt; }

  // Over, and the last messages sent: the server reports and lets go.
  virtual bool done() const = 0;

  // For the result the server posts to the lobby.
  virtual End end() const = 0;
  virtual std::uint64_t frames() const = 0;            // steps (or frames) played
  virtual bool seat_joined(std::size_t seat) const = 0; // ever seated
  virtual std::string result_json() const { return "null"; }
};

// Makes the match for a room of `seats` seats from the room's options, sending
// through `io`. Null: this game cannot run these options (the server answers
// the lobby 400, as today).
using MatchFactory = std::function<std::unique_ptr<HostedMatch>(
    session::MatchIo& io, std::size_t seats, const json::Value& options)>;

}  // namespace npk::gameserver
```

and in `GameServerConfig`:

```cpp
  SimulationFactory factory;     // a rollback game: as today
  MatchFactory match_factory;    // any other kind of match
  // Exactly one of the two is set; create() refuses otherwise.
```

and in `gameserver/main.hpp`, beside `run(SimulationFactory)`:

```cpp
int run(MatchFactory factory);
```

How it fits:

- `Room` holds a `std::unique_ptr<HostedMatch>` instead of a `Simulation` and a
  `Match`. For a `SimulationFactory`, the server wraps the existing pair in a
  `RollbackMatch` adapter (a `HostedMatch` that forwards to `session::Match`,
  with `frames()` = `next_frame()` and `result_json()` = the simulation's). The
  rollback path, its tests and ledgefall do not change.
- `handle_join`, `update`, `end_room` and `queue_result` call the interface
  above instead of `session::Match` directly. The result body stays the same
  shape (`outcome`, `frames`, `joined`, `result`).
- **Joining a running match**: decision 0006 asks that a seat be held for the
  whole match. With the interface, the server asks `seat_connected(i)` and
  `add_player(id, i)` at any time; whether a late or returning player is let in
  is the match's answer. For cosmic-frontier the answer is always yes (a player
  who drops comes back into their seat; play never paused). This needs no more
  from netplay-kit than not refusing joins after the start in the server
  itself (today `session::Match::add_player` refuses after the start; the
  adapter keeps that for rollback until 0006's mechanism lands).

What cosmic-frontier would do with it (for the reviewer; not part of the
request): its `ServerMatch` (`include/cosmic_frontier/server_match.hpp`)
already has this shape (`on_message`, `on_disconnect`, `step`, outgoing
messages). A `HostedMatch` adapter in this repository would seat players by
seat number (the token check moves to netplay-kit's `Join`, so the game's own
`Hello` keeps only the version and level check), step at 60 Hz with
`next_wake()` giving the next step's time, and end the match at the score
limit or time limit with a `result_json()` of the scores.

### Tests we would expect

- A toy `HostedMatch` (the toy game's simulation is enough to echo messages):
  rooms assigned by `POST /rooms` are hosted by it; `Join` with the right token
  seats the player at the right seat; a wrong token, a taken seat and a room
  that does not exist fail as today; `done()` posts a result with the match's
  `end()`, `frames()`, `seat_joined()` and `result_json()`.
- A `GameServerConfig` with both factories, or neither, is refused by
  `create()`.
- The rollback game's existing game-server tests pass unchanged through the
  adapter.

## 2. Up to 64 seats

- `npk::gameserver::kMaxSeats` is 16 and fixed. Ask: a `max_seats` in
  `GameServerConfig` (default 16, at most 64), `NPK_MAX_SEATS` in
  `gameserver/main.hpp`'s environment.
- The lobby's `LobbyConfig::max_seats` is already a setting (default 16) but
  `apps/npk_lobby.cpp` does not read it from the environment. Ask: the same
  `NPK_MAX_SEATS` there.
- The rollback code's own limits (`session::msg::shape_supported`) stay what
  they are: a rollback game with 64 seats would still be refused there; only
  hosted matches use the higher limit.
- Room `options` (1 KiB) are enough for cosmic-frontier: the level name, the
  score and time limits, and how many seats bots fill.

## 3. Waking on time

`gameserver/main.cpp` runs `server->update(now)` and then
`sock->wait_readable(2)`: the loop ticks every 2 ms when no datagram arrives.
A 60 Hz match then steps up to 2 ms late, which shows up as jitter in its
clock (cosmic-frontier's clients run their step clock from the server's). Ask:
`GameServer::next_wake()` (the earliest `next_wake()` of its matches, and its
own timers), and the loop waits until then (at most the current 2 ms, at least
0) instead of always 2 ms. A rollback match can leave `next_wake()` empty and
nothing changes for it.

## Smaller things noticed (not needed for this request)

- The transport sends an acknowledgement-only packet each time it is updated
  after receiving something. A server receiving 60 input packets a second from
  each player and sending 30 updates sends each player about 90 packets a
  second (cosmic-frontier measured it: 64 bytes of headers each). A delayed
  acknowledgement (send it only if no data packet goes out within a few
  milliseconds, or piggyback on the next one) would cut that to about 30 and
  roughly halve the bytes on the wire. Recorded in cosmic-frontier's
  `docs/design.md`, "What I need from the owner session".
- `Join`'s token is 16 bytes, and cosmic-frontier's own match token is now 32
  (the deploy host generates 32-byte values); with the lobby that token goes
  away, so nothing is needed. Noted only so it is not mistaken for a request.

## What cosmic-frontier does meanwhile

It goes on with its own `cf_server` (one match, one shared token from the
stack's environment) and builds milestone 5's scoring rules, scoreboard, end
of match and server-side bots on it. When this lands, cosmic-frontier pins
the new netplay-kit commit, adds the `HostedMatch` adapter, moves its stack to
the lobby and game server (as ledgefall's), and the Mac app gets a room list
and joins through the lobby.
