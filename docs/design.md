# cosmic-frontier: design

The brief (`docs/brief.md`) is fixed; this document is the designer's, and the
project's agent keeps it in step with the code. Hard-to-reverse choices will
get a record in `docs/decisions/`.

Status: **accepted, 2026-12-12** (the owner: "all picks"). Proposed
2026-12-11. Milestone 1 is built (see "Milestones").

Sources read for this draft: netplay-kit `docs/design.md` and
`docs/decisions/0001` to `0007` at commit `74fded0c` (2026-12-07); ledgefall
`docs/architecture.md` at `a9b59806` (2026-10-20); Jolt Physics' own
`Docs/Architecture.md` and release notes at tag `v5.7.0` (2026-11-14, commit
`cf16769b`), the newest release.

## In one page

- **What it is.** A first-person shooter for up to 8 friends on Macs, with a
  game server on Linux. Built from our own C++: Jolt for physics,
  netplay-kit for the network connection, lobby and deploy, and our own
  renderer, level format and asset tools, kept very small at first.
- **How the network works.** Not ledgefall's model. Ledgefall sends only
  button presses and every computer runs the whole game in lockstep
  ("rollback"). That suits a 2D fighter with 4 players. A shooter uses a
  different model: the **server runs the one real game**, players send only
  what they pressed and where they aimed, and the server sends each player a
  compact picture of the world 30 times a second. Your own movement shows
  at once because your Mac guesses ahead and corrects quietly. Other players
  are drawn a moment in the past and slide smoothly between pictures. When
  you shoot, the server looks at the world as you saw it (up to a limit) to
  decide the hit.
- **Why this model fits "efficiency first".** The work and the bytes depend
  on what each player can see, not on the whole match, so it can later send
  each player only what is near them. That is what lets the player count
  grow past 8. The rollback model cannot do that: every player must receive
  every other player's input.
- **First playable step.** Two Macs walking around one box-shaped level and
  seeing each other move, through the real game server, over the real
  network path (the tailnet). Shooting comes next, then a scored match.
- **Measured from the start.** Headless bots fill matches in CI at 8 and at
  64 players; every PR reports bytes per player per second and server time
  per tick, and CI fails when a budget is broken.

## Owner decisions

Each question has lettered options, my pick and why. The owner answered on
2026-12-12: "all picks", so every decision below takes the pick.

### 1. Setting and look

**Answered by the owner, 2026-12-12: A.**

What the game looks like decides how much art work each level costs.

- **A.** Space-station and moon-base interiors, flat-shaded: corridors,
  hangars, airlocks, with simple coloured lighting and no textures at first.
- **B.** Outdoors on an asteroid or moon surface: rocks, craters, open sky
  and stars.
- **C.** Abstract arena: geometric shapes floating in space, no story.
- **D.** Not space at all (tell me what).

**Pick: A.** Rooms and corridors are built from boxes, so the first level
format (a list of boxes) is already enough for real levels, the renderer can
stay simple for a long time, and walls limit what each player sees, which
later cuts bandwidth. B needs terrain and long sight lines (more to send, more
to draw); C is cheapest but has the least character. The name fits A.

### 2. Movement style

**Answered by the owner, 2026-12-12: B (grounded plus a short jetpack boost, after the first playable step).**

This is most of how a shooter feels, and it shapes every level.
**Hard to change later:** levels are built for one movement style.

- **A.** Grounded: run, jump, crouch. Classic and easiest to learn.
- **B.** Grounded plus a short jetpack boost (a few seconds of fuel that
  refills on the ground): adds height and chases between floors.
- **C.** Low gravity everywhere: long floaty jumps.
- **D.** B, plus low-gravity or zero-gravity zones in some levels.

**Pick: B**, added after the first playable step (which is plain walking).
The boost gives skilled players something to master and uses the vertical
space that station interiors have, while one short burst keeps fights
readable. Low gravity (C, D) is a per-level setting that can come later
without changing anything else. Costs: B needs levels with height and a fuel
number in the player state (one byte on the wire).

### 3. Game modes and what makes a match fun

**Answered by the owner, 2026-12-12: A (free-for-all deathmatch first, then teams).**

- **A.** Free-for-all deathmatch: everyone for themselves, first to a score or
  most points when time runs out. Then team deathmatch.
- **B.** Teams from the start, with an objective (capture a flag, hold a
  zone).
- **C.** Rounds with no respawn (last player or team standing).

**Pick: A**, first to 15 or 10 minutes, respawn after 3 seconds at the spawn
point farthest from others. It works with 2 players or 8, needs nothing but
shooting and a score, and is what the brief's third step ("a match with a
score") asks for. Team deathmatch is a small step after it; objective modes
and rounds come once the basics are fun. Tell me if you picture something
else as the heart of it.

### 4. Weapons

**Answered by the owner, 2026-12-12: A first, then B.**

**Owner clarification, 2026-12-13:** at least two equipment slots, with
switching. Picking up plasma keeps the rifle. Two is a minimum, not a cap.

- **A.** Everyone has the same weapon; skill decides.
- **B.** Weapons are pickups placed in the level; you start with a basic one.
- **C.** Choose a loadout when you spawn.

**Pick: A first, then B.** Start with one instant-hit rifle (a "hitscan"
weapon: the shot is a line, judged at once), then add one slow projectile
weapon (a plasma launcher) and make it a pickup. Pickups give players a
reason to move around the level and to fight over places. A loadout screen
(C) is menu work that can wait. All weapon names and looks are made here.

### 5. Mouse and keyboard, controller, or both

**Answered by the owner, 2026-12-12: B.**

- **A.** Mouse and keyboard only.
- **B.** Mouse and keyboard first; controller later, behind the same input
  actions.
- **C.** Both from the start.

**Pick: B.** Aiming with a mouse is the standard for this kind of game, and
Mac players nearly all have one. The input code maps keys and buttons to
actions (move, jump, fire, boost, look), so adding a controller later is the
controller code alone. The catch with controllers: thumb-stick aiming needs
"aim assist" to compete with a mouse, and aim assist in a mixed match is a
fairness question you would want to decide then, not now.

### 6. Player characters

**Answered by the owner, 2026-12-12: D now; A or C when characters come (A only if the owner is content for his characters to be public, so that one condition is asked again then).**

Your animation library's characters carry skeletal animation and export as
USDZ. On a Mac, Apple's own ModelIO can read USDZ, including skeletons and
animation, so a small converter tool on the Mac can turn them into this
game's compact format; nothing needs a third-party library. **But this
repository and its releases are public:** anything shipped with the game is
visible to everyone.

- **A.** Use your animation library's characters, converted by a Mac tool
  into the game's format, and published with the game.
- **B.** Use them, but keep the art out of this public repository (fetched
  from a private place when you build the Mac app). Players still receive it
  inside the app, so it is not secret, only unpublished as source.
- **C.** Make simple characters here (built from shapes in code: a suit, a
  helmet, a visor) and keep your library out of it.
- **D.** Capsules with a colour and a visor for now; decide when shooting
  works.

**Pick: D now, then A or C.** Nothing before the scored match needs a
character model: the server only ever sees each player as a capsule and a
head sphere (that is what shots hit), so this choice changes the look, never
the game rules or the network. I lean to A if you are content for those
characters to be public under the game's licence; if not, C. B is possible
but adds a private step to every build.

### 7. Where the server-owned network mode lives

**Answered by the owner, 2026-12-12: C.**

netplay-kit today has one mode (rollback) and its game server can only host
rollback matches. This game needs a second, server-owned mode.

- **A.** Build the new mode inside netplay-kit from the start.
- **B.** Build it here, prove it in this game, then move it to netplay-kit.
- **C.** Split: the general part goes to netplay-kit now, and the
  shooter-specific part is proven here first.

**Pick: C.** What netplay-kit should do now is small and general: let its
game server and lobby host a match that is not a rollback match (rooms,
tokens, joining, results stay as they are), so this game uses the same
lobby, home page and deploy as ledgefall. I would ask for that through the
owner session as a netplay-kit request when we reach the scored match
(milestone 5). The prediction, snapshot and hit-rewind code is new and will
change a lot while we find out what feels right; building it here, in a
folder that knows nothing about this game, lets it move fast, and it moves
to netplay-kit once it has settled (after milestone 5). A would make every
experiment a change in another project; B risks this game growing its own
copy of the hosting code.

### 8. Hosting, and how friends reach the server

**Answered by the owner, 2026-12-12: A now, B later.**

- **A.** Your PC, through the existing runner lane, with friends joining via
  a Tailscale share (as ledgefall does). Free; each friend installs Tailscale
  once.
- **B.** A rented public server (around 5 to 10 dollars a month). Friends need
  nothing but the game. Needs work netplay-kit has deferred (encrypted game
  packets, HTTPS for the lobby, invitations or sign-in), because the server
  would face the whole internet.
- **C.** Your PC with a port opened on your router. Free, but exposes your
  home network, and needs the same work as B.

**Pick: A now, B when you want strangers or many more players.**
netplay-kit's measurement (decision 0005 and its design, "Network path")
shows the tailnet path adds about 1 ms on your network; friends elsewhere get
a direct path or, failing that, a relay with tens of milliseconds more, which
the game shows them. A also keeps the server's address private. Upload speed
matters: at 8 players the server sends about 0.3 Mbit/s in total; at 64
players, before "nearby only" sending, about 9 Mbit/s (see budgets).

### 9. Simulation and update rate (feel against cost)

**Answered by the owner, 2026-12-12: B (60 steps a second, 30 updates a second).**

How often the server moves the world, and how often it tells players.
**Hard to change later:** movement numbers and bandwidth budgets are tuned to
it.

- **A.** 30 moves a second, 30 updates a second. Cheapest; movement and
  shots feel a little coarse.
- **B.** 60 moves a second, 30 updates a second.
- **C.** 60 and 60. Smoothest; about twice the bandwidth of B.

**Pick: B.** 60 steps a second makes your own movement and aim crisp (they
are predicted on your Mac at that rate), while 30 updates a second is plenty
for drawing other players smoothly. Compared with C it halves the bytes the
server sends; compared with A it costs server time, which the budgets below
keep in check. Far-away players could later be updated less often.

### 10. How far back a shot is judged

**Answered by the owner, 2026-12-12: 250 ms** (first B, 200 ms; changed
the same day after the measurement below).

The server checks a shot against where the targets were on the shooter's
screen, which is up to a round trip plus a short drawing delay in the past.
Allowing more makes high-latency shooters fair; it also means a target can
occasionally be hit just after stepping behind a wall.

- **A.** Up to 100 ms: suits friends on nearby connections.
- **B.** Up to 200 ms.
- **C.** Up to 300 ms.

**Pick: B.** Friends on the tailnet are well under this; a friend on a
relayed path (tens of ms more) still gets fair hits. Beyond 200 ms the
shooter must lead the target a little. It is one number and easy to change.

**Changed to 250 ms (the owner: "go with 250 ms for decision 10").** Built
and measured at milestone 4, a shooter's screen is a round trip plus about
140 ms behind the server, not the 70 ms assumed above (the input arrives two
steps early on purpose, both ends work in whole steps, an update is on
average one step old, and others are drawn four steps back). At a 40 ms
round trip a shot is judged 181 ms back, so 200 ms covered round trips up to
about 60 ms only. 250 ms covers round trips up to about 110 ms, enough for a
friend on a relayed tailnet path; beyond that the shooter leads a little.

### 11. What "much more" players means

**Answered by the owner, 2026-12-12: B (about 64).**

You want to raise the count well beyond 8 later. The number decides how big
levels get and when "send only what is near" must be built.

- **A.** Around 16 to 24.
- **B.** Around 64.
- **C.** Hundreds.

**Pick: B as the design target.** CI runs 64 bots in one match from the
second milestone, so we always know what 64 would cost. Sending only nearby
players is designed in now and built when those numbers say so. C would need
several servers per match, a different project.

## How the brief's points are met

### 1. The server owns the match

- A player's Mac sends inputs only: which movement keys, jump, fire, boost,
  and the look direction, tagged with the step they belong to. It never sends
  a position, a hit or a score.
- The server checks every input: one per step, movement values in range, look
  angles normalised, fire allowed only when the weapon's rate permits. It moves
  every player itself, so a faster-than-allowed player or a shot through a
  wall cannot happen however a client lies. An input that never arrives is
  replaced by that player's previous one.
- Hits, health, deaths, respawns and score are decided on the server and sent
  as events.
- Every parser, limit and rate limit is written as if the client were a
  stranger on the internet, as netplay-kit's rules ask.

### 2. It must feel immediate

- **Your own movement and aim: prediction and reconciliation.** Your Mac runs
  the same movement code as the server for your player only, applies each
  input at once and keeps the last second of inputs. Every update from the
  server says "your player was here after your input N". The Mac compares,
  and if it differs, puts the player where the server says and replays the
  inputs after N (a few dozen cheap steps). The view is never rotated by the
  server: your aim is always yours.
- **Fewer corrections by design.** Movement is the same code on both sides, and
  Jolt is built in its cross-platform deterministic mode (see Physics) so a Mac
  (ARM) and the server (x86) compute the same position from the same inputs.
  The server also rounds every player's position to the precision the wire
  carries at the end of each step, so what it sends is exactly what it holds.
  A correction then happens only when something real differed (another player
  blocked you, you were hit).
- **Timing.** The client runs a little ahead of the server's clock (half the
  round trip plus a small safety margin) so each input arrives just before the
  server needs it. Each update says whether this player's inputs are arriving
  early or late, and the client speeds its clock up or down by a few percent
  to follow. netplay-kit's clock sync supplies the round trip and the offset.
- **Other players: interpolation.** They are drawn about 2 updates (around
  70 ms) in the past, sliding between the two updates around that time, so
  they move smoothly even when a packet is lost. The delay grows a little
  when the connection is jittery and shrinks back when it calms.
- **Shots: the server rewinds.** The server keeps where every player's capsule
  and head were for each of the last 300 ms of steps (a small ring of
  positions, 16 bytes a player a step). A fire input carries the step it was
  made at and the moment of the past the shooter was looking at. The server
  puts every other player back where they were then, up to the limit in
  decision 10, and checks the shot's line against them and against the
  level as it is now. The shooter sees a hit marker when the server confirms,
  so a hit is never shown and then taken back.

### 3. Efficiency is measured, not claimed

See "Efficiency budgets and how they are measured" below. In short: exact byte
counts from bots on a simulated network, and server time per step, at 8 and 64
players, in every CI run, compared with committed budgets.

The snapshot format is built for "send only what is near" without building it
yet: every update is made for one player, listing the entities that player is
sent, each as a change against the last update that player confirmed. Today
the list is "everyone". Later a filter (distance, line of sight through rooms)
picks the list, and players left out simply drop off and come back as new.
Nothing else in the format changes.

### 4. One simulation, two platforms

The shared C++ (built and tested on Linux and macOS, as CI already does):

- `core`: the level, players, movement, weapons, rules; the server's match;
  bots. Uses Jolt.
- `net`: the snapshot format, delta encoding, prediction and reconciliation,
  interpolation, the rewind buffer. Knows nothing of this game (decision 7).
- `client`: everything the Mac app does that is not the window: the client's
  match, the camera, turning the world into a list of things to draw, the
  input actions. Tested headless on Linux.
- `server/` and `tools/`: the server executable and the bot executable.

macOS only, behind four small interfaces (`Window`, `Renderer`, `Input`,
`Audio`) defined in `client`:

- `app/macos/`: an Objective-C++ app (AppKit window, Metal renderer,
  GameController framework's `GCMouse` and `GCKeyboard` for raw mouse movement
  and keys, `AVAudioEngine` for sound). No Swift and no third-party library:
  Objective-C++ calls the C++ directly and Metal natively, so there is no C
  layer to keep (ledgefall needed one for Swift). Built by CI's macos job and
  on your Mac; this PC cannot build or see it.

A different platform later means four new implementations of those
interfaces, nothing else.

### 5. Do not write what exists

| Need | From | Notes |
| --- | --- | --- |
| Physics: movement against the level, line checks for shots, later moving objects | Jolt Physics, `FetchContent` at a pinned commit (today `v5.7.0`, `cf16769b`) | MIT. `CharacterVirtual` is the player body: walls you slide along, steps, slopes, sticking to the floor going down |
| UDP connection, handshake, reliable and unreliable channels, round trip and clock sync, simulated lossy network for tests | netplay-kit `transport`, pinned commit (today `c3ebc2af`) | Used as it is |
| Lobby, rooms, join tokens, game-server registration, results, home page, Docker images, deploy | netplay-kit, after the change asked for in decision 7 | Until then, the server is started with one match and players connect by address |
| Renderer | ours | First version: flat-shaded boxes and capsules, one shader, one draw per kind of shape, no textures, no shadows. A few hundred lines |
| Level format | ours | First version (`include/cosmic_frontier/level.hpp`): a text file listing boxes (centre and size in whole centimetres, rotation in whole degrees, colour, solid or not) and spawn points. Integers only, so every platform reads the same world. A box may be tilted, which is how ramps are made. The same file makes Jolt's static bodies and the renderer's boxes. A level editor waits until levels outgrow hand editing |
| Asset pipeline | ours | Nothing until characters (decision 6); then a Mac-only converter from USDZ through ModelIO to a compact mesh-and-skeleton file |
| Changes netplay-kit needs | a PR there, through the owner session | Hosting non-rollback matches (decision 7). The client app links only netplay-kit's transport, as ledgefall does (the rest of netplay-kit needs a newer macOS than the app's floor) |

### 6. Playable early, in small steps

See "Milestones". The first playable step is milestone 3; milestones 1 and 2
are its two halves, each tested on its own.

One point argued in the open: "over the real network path" in milestone 3
means the real server executable in its Docker image on the PC's tailnet node,
reached by the Macs over UDP through netplay-kit's transport. It does **not**
include the lobby: players type the server's address, and the server holds one
fixed match. The lobby needs netplay-kit's change (decision 7), and tying the
first playable step to another project's work would only delay it.

### 7. Bots from the start

The bot is a client without a window: the real `client` code, the real
transport, a small brain choosing inputs (wander between waypoints, turn to
face, later aim and shoot with a set accuracy and reaction time). It is used
in three ways:

- tests: the network tests run 2 to 64 bots against a server on netplay-kit's
  simulated network (loss, delay, jitter, all from a seed, so every run is
  identical) and check that clients converge and nothing breaks;
- load: the same, measured (budgets below);
- play: the server can fill empty seats with bots running inside it (no
  network), so two friends can have an 8-player match.

### 8. Original work

All levels, names, weapons, characters, colours and sounds are made here (or
come from your own animation library if you choose decision 6A). No outside
asset generators or paid services. Nothing is copied from an existing game.

## Physics (Jolt)

Checked against Jolt's own documentation at `v5.7.0`:

- **Cross-platform determinism on.** Jolt's `CROSS_PLATFORM_DETERMINISTIC`
  option makes results identical across compilers, operating systems and
  CPU kinds (ARM Macs and x86 servers are both in its tested list) for about
  8% more physics time. We pay it: fewer corrections for the player
  (point 2), replays and a golden-hash test that runs on Linux and macOS in CI.
  It also obliges our own movement code to follow Jolt's rules: precise
  floating point (`-ffp-model=precise -ffp-contract=off`), Jolt's `Sin`/`Cos`
  rather than the standard ones, no `std::sort` on things that can tie, and
  every change to the physics world made in the same order on both sides.
  Since `v5.7.0` the simulation itself is always deterministic (the old
  `mDeterministicSimulation` switch is gone).
- **Characters are `CharacterVirtual`**, not rigid bodies: the documentation
  recommends it for players (sliding along walls, stairs, slopes, sticking to
  the floor) and it runs when we call it, so the client can re-run only its own
  player during reconciliation. Shots do not see `CharacterVirtual`s, so shot
  checks test the level with Jolt and the (rewound) player capsules with our
  own small capsule-and-sphere test.
- **One `PhysicsSystem` per match**, run single-threaded on the server (many
  matches can run on separate threads later). The static level is one set of
  box bodies created at match start in file order.
- **Floats, not doubles.** Jolt is accurate within about 5 km of the origin;
  levels are a few hundred metres. SI units throughout (metres, seconds).
- **Build.** `FetchContent` with `SOURCE_SUBDIR Build` (Jolt's own example
  does this) at a full commit SHA, bumped only in a PR of its own; Jolt's
  samples, viewer, tests and debug renderer are off; the same defines on
  every platform (a requirement of determinism). The pin bump and the build
  options get a decision record when they land (milestone 1).

## Network protocol (first version)

On top of netplay-kit's transport. Bytes are payload, not counting the
transport's 16-byte header and the 48 bytes of IPv6 and UDP.

- **Input, client to server, every step (60 a second), unreliable.** The last
  three steps' inputs, so a lost packet costs nothing: each is the step number
  (delta-coded), movement keys and buttons (1 byte), yaw and pitch (2 bytes
  each, about 0.005 degrees), about 6 bytes a step. Plus the number of the
  last update received. About 24 bytes a packet.
- **Update, server to client, 30 a second, unreliable.** Header: the step,
  which earlier update it is a change against, the last input of yours applied,
  and how early or late your inputs are arriving (about 8 bytes). Your own
  player in full (position to 1/512 m, velocity, state, health, fuel, about
  20 bytes) for reconciliation. Then each other entity sent to you: id,
  which fields changed, the changed fields quantised (position to about
  1/64 m, yaw 1 byte, pitch 1 byte, animation state), typically 5 to 8 bytes
  for a moving player and nothing for a still one. Then events (shots, hits,
  deaths, score), each repeated until an update carrying it is confirmed.
- **Reliable channel**: joining, the level and match settings, the end.

## Efficiency budgets and how they are measured

Starting budgets. They are estimates from the format above; milestone 2's
first measurement replaces them with real numbers, and from then on a PR that
changes a measured number says so.

| What | 8 players | 64 players (everyone sent to everyone) |
| --- | --- | --- |
| Server to each player, payload | at most 3.5 KB/s | at most 16 KB/s |
| Server to each player, on the wire (with headers) | about 5 KB/s | about 18 KB/s |
| Each player to server, payload | at most 2.5 KB/s | at most 2.5 KB/s |
| Server time per step (60 a second), whole match | at most 0.5 ms (3% of a step) | at most 4 ms (24% of a step) |
| Server memory per match | at most 32 MB | at most 64 MB |
| Server upload in total, on the wire | about 0.3 Mbit/s | about 9 Mbit/s |

The 64-player down rate is the one "send only what is near" will cut: once
it exists the budget at 64 drops towards the 8-player figure for a level where
you see a dozen others at a time. On the tailnet, WireGuard adds about 32 bytes
a packet on top.

**Measured at milestone 2** (`cf_loadtest`, wander bots in the box room, 20 ms
delay, 5 ms jitter and 1% loss each way; Release build on this PC;
`bench/baseline.json`):

| What | 8 players | 64 players |
| --- | --- | --- |
| Server to each player, game payload | 1.53 KB/s | 8.36 KB/s |
| Server to each player, on the wire | 7.38 KB/s | 14.2 KB/s |
| Each player to server, game payload | 1.36 KB/s | 1.36 KB/s |
| Each player to server, on the wire | 5.44 KB/s | 5.43 KB/s |
| Server time per step, median (p99) | 24 µs (37 µs) | 0.81 ms (1.04 ms) |
| Corrections of a player's own prediction | 0.9 a second | 8 a second (crowded: 64 bots in a 40 m room) |

The game's own bytes are well inside budget. The wire figure is not what the
estimate said: the transport sends about 90 packets a second to each player
(30 updates and about 60 packets carrying only acknowledgements), and every
packet costs 64 bytes of headers before any game data. Fixing that is a
netplay-kit change (see "What I need from the owner session"); it would bring
the 8-player wire figure to about 3.6 KB/s.

**Measured at milestone 4** (the same, with bots that aim and shoot: six
shots a second while someone is in sight). "Fighting" is a normal match:
players go down and are out of the world for three seconds, which makes it
cheaper than milestone 2's walking. "No damage" is the worst case: shots are
fired, judged and sent, but nobody goes down, so everyone is simulated and
sent all the time.

| What | 8, fighting | 8, no damage | 64, fighting | 64, no damage |
| --- | --- | --- | --- | --- |
| Server to each player, game payload | 1.21 KB/s | 2.13 KB/s | 6.31 KB/s | 11.6 KB/s |
| Server to each player, on the wire | 7.07 KB/s | 7.98 KB/s | 12.2 KB/s | 17.4 KB/s |
| Each player to server, game payload | 1.40 KB/s | 1.48 KB/s | 1.38 KB/s | 1.40 KB/s |
| Server time per step, median | 9 µs | 28 µs | 0.19 ms | 1.0 ms |
| Shots, hits, take-downs a minute | 693, 399, 81 | 2013, 1977, 0 | 3372, 2940, 642 | 7110, 7050, 0 |

Every figure is inside its budget. What shooting costs: a fire input carries
one more byte; each update carries the others' shots since the last one
(about 8 bytes each, sent once) and the hits and take-downs this player has
not confirmed (about 3 bytes each, repeated until confirmed); and players who
aim move their view every update, which is most of the growth from
milestone 2 at 64 (yaw and pitch now send a small difference in 5 bits
instead of 8 when the aim moved a little).

How they are measured:

- **`cf_loadtest`** (a test executable, milestone 2): one server and N bots in
  one process on netplay-kit's simulated network, with a set loss, delay and
  jitter from a seed, for 60 seconds of game time. It reports, per player per
  second, payload bytes each way (exact: counted at the transport), wire bytes
  (payload plus headers), and server time per step (median and 99th
  percentile, measured around the server's step: physics, rules, building and
  sending updates). It also checks that the bots' predicted positions match the
  server's within a tolerance.
- **In CI**, on every push, on Linux: N = 8 and N = 64. Byte counts are exact
  and repeatable (same seed, same bytes), so CI **fails** when one exceeds its
  budget. Time on shared CI machines is noisy, so CI fails on time only at
  twice the budget, and prints the numbers in the job summary every run.
- **Committed baseline** `bench/baseline.json`: the numbers from `main`. A PR
  that moves a number by more than 5% (bytes) or 20% (time) says so in its
  description with the before and after.
- **On the real path**: the server logs the same counters every minute; when
  you play, those are the real numbers.

## Milestones

1. **The world, headless.** Jolt pinned and built on Linux and macOS; the level
   format and one box level (a room, a ramp, a raised floor, pillars); a player
   that walks, jumps and slides along walls with `CharacterVirtual` from
   inputs; a bot brain that wanders; a cross-platform golden-hash test of a
   scripted run on both CI machines. No network, no window.
   **Built.** `World` (`include/cosmic_frontier/world.hpp`), `Input`, the level
   format and `levels/box.level` (40 m square, 4 m walls (12 m since the boost), a raised floor at
   1.5 m up a 20-degree ramp, three 25 cm steps, four pillars, eight spawn
   points), `WanderBot`, and decision `0001-jolt-pin.md`. Movement: 6 m/s on
   foot, jumps about 1.2 m high, gravity 20 m/s², 46-degree slopes walkable;
   players block each other. Positions are rounded to 1/512 m and velocities
   to 1/256 m/s at the end of every step. First measurement of server time per
   step, wander bots in the box room, Release build, this PC (x86_64):
   8 players about 8 µs median (budget 500 µs), 64 players about 0.3 ms
   (budget 4 ms). Milestone 2's `cf_loadtest` adds the network's share.
2. **The network, headless.** The server executable on netplay-kit's transport
   with one fixed match (players connect by address with a shared match
   token); the update format with deltas; client prediction and
   reconciliation; interpolation; the bot client; `cf_loadtest` with budgets in
   CI at 8 and 64; the server's Docker image.
   **First half built** (the netcode, without sockets): `net/` (bit packing and
   delta-coded snapshots, game-agnostic), the messages (`protocol.hpp`),
   `ServerMatch` and `ClientMatch` (prediction, replay on correction, the
   input-lead clock, interpolation of others), their hosts on netplay-kit's
   transport (`host.hpp`), `cf_loadtest` and `scripts/bench`, and decision
   `0002-netplay-kit-pin.md`. A player's state is exactly (position,
   velocity): the world finds contacts again after rounding each step, so the
   client's replay of its inputs from the server's state matches the server
   bit for bit (`tests/movement_test.cpp`, `tests/netcode_test.cpp`). The
   second half is the server and bot executables over UDP and the Docker
   image. **Built:** `cf_server` (one match on a UDP port, the token from
   `CF_MATCH_TOKEN`, a line of counters a minute), `cf_bot` (N real clients
   with the wander brain), the image (`Dockerfile`, `docs/server.md`), and
   two end-to-end tests: the executables on loopback (`scripts/e2e`, in
   verify) and the images container to container (`scripts/image-e2e`, CI's
   image job).
3. **First playable: two players walking in one box level over the real
   network path.** The Mac app: window, flat-shaded Metal renderer of the box
   level and capsule players, mouse look, WASD and jump, connect by address.
   The owner session deploys the server image to the PC's tailnet node and two
   Macs walk around together. (I need the deploy and a node from the owner
   session here.)
   **App built** (waiting for the deploy): `cosmic_frontier::client`, the
   client without a window, built and tested on Linux (the camera and its
   matrices, the meshes, the level as boxes, mouse look that turns at once
   every frame, keys to inputs, drawing one's own player smoothly between
   steps, and a test where two clients join a server, see each other and
   walk); and `app/macos`, the AppKit window and the Metal renderer around
   it (one pipeline, one light, fog, instanced boxes and capsules; a dark
   visor shows where a player faces). The app asks for the server and the
   match token and remembers them. `CosmicFrontier --check` renders one
   frame off screen and checks it is not blank; CI's macOS job builds the app
   and runs that. No one has seen it on a screen yet: this PC has no Mac.
   **Deploy side built:** `deploy/stack/` (a userspace Tailscale sidecar
   `cosmic-frontier` and `cf_server` in its namespace on UDP 7777, a
   `/healthz` answered by the game loop) and the runner lane
   (`.github/workflows/deploy.yml`), as ledgefall's. The match token now also
   takes the deploy host's generated form (protocol version 2).
4. **Shooting.** The hitscan rifle, health, the server's rewind check, hit
   markers, death and respawn, simple sounds, crosshair. Bots aim and shoot.
   **First half built** (the rules, headless): `combat.hpp` (the rifle: 20 a
   body hit, 40 a head hit, six shots a second, 100 health; respawn after 3
   seconds at the spawn point farthest from everyone), the server's rewind
   (where everyone was for the last 32 steps; a fire input says how far back
   its screen was; at most 250 ms, decision 10), shots and events in the updates (protocol
   version 3), the client stopping its player while down, and bots that see,
   aim (with a reaction time, a turn speed and a wandering aim) and shoot.
   `tests/combat_test.cpp`, a shooting case in `tests/netcode_test.cpp`, and
   the load test's bots fight. **Second half built:** what the player sees
   and hears (`client/game_client.hpp`, tested on Linux; `app/macos`): your
   own shots shown at once (tracer, flash, sound) while the hit marker waits
   for the server's word; others' tracers and shots heard by distance and
   side; a red flash when hurt; the crosshair, hit marker and health bar as
   a 2D layer; the rifle in view; a kill feed and, while down, who took you
   down and when you are back. The sounds are made in code
   (`client/sounds.hpp`: tones and noise, no recordings). Players are named
   by their suit colour until the lobby gives them names (milestone 5).
5. **A match with a score.** Free-for-all to 15 or 10 minutes, scoreboard,
   end screen; through netplay-kit's lobby and home page once the hosting
   change (decision 7) has landed there; server-side bots fill seats.
   **Scoring built** (on cf_server, before the lobby):
   - *The match* (`server_match.hpp`; `MatchPhase` in `protocol.hpp`). With
     fewer than two players it waits, and take-downs then are not counted.
     With two or more, a match begins: each take-down is a point; first to 15
     or the most after 10 minutes wins. Level on points, fewer times taken
     down wins; level on both, the win is shared. Then 15 seconds of end
     screen, with everyone out of the world and no one firing, and the next
     match, everyone back at the spawn points with the scores at zero.
   - *Whose score:* a seat's. A player who leaves takes their score with
     them; a newcomer starts at zero (and, on the end screen, waits for the
     next match). Reconnecting into one's seat comes with netplay-kit's
     seats (its decision 0006).
   - *Server-side bots* (`--fill N`): while anyone plays, the server fills
     the match with bots up to N players, with cf_bot's brain, seeing everyone
     where they are now (the reaction time and wandering aim keep them
     beatable). A person who joins a full match takes a bot's seat; the bots
     leave with the last person. The deploy fills to 8.
   - *On the wire:* updates carry the phase, the limits and only the
     scoreboard rows that changed since the update the player last confirmed
     (each row its whole value, so a repeat does no harm). Protocol version 4.
     About 4% more bytes to each player while fighting (50 B/s at 8 players).
   - *In the app:* the score and the clock top right ("You 3 | Leader 5 of
     15 | 7:42"), Tab for the scoreboard (take-downs, times down, bots
     marked), the end screen (who won, when the next match begins, the
     scoreboard), and a sound for winning or not.
   - *Fixed on the way:* a player joining while another was down could be
     given the down player's seat (the seat looked free while its player was
     out of the world).
   **Lobby, the game's side built** (netplay-kit pinned at `6fb5f63b`, with
   its HostedMatch):
   - *A room is one match.* Whoever opens it chooses the people's seats and
     the options (bots beside them, the score and time limits; public, like
     the room's name). Everyone takes a seat and says ready; the lobby hands
     the room to `cf_gameserver` (netplay-kit's game server running our match,
     `hosted.hpp`), which checks each player's token with netplay-kit's Join.
     The match begins when every person has arrived (or 20 seconds after the
     first), plays to the end screen ("Back to the lobby in 12 s"), and the
     game server reports the scores and the winners to the lobby, where the
     room shows them as finished. A rematch is a new room.
   - *Seats:* the lobby's seat is the game's seat; bots sit in seats after
     the people's. A person who drops keeps their seat and score and may come
     back with the same token (netplay-kit's decision 0006 policy: the match
     never pauses). No one coming within a minute is a no-show; everyone gone
     for 30 seconds, abandoned.
   - *The lobby client* (`lobby_client.hpp`) is shared C++: the app gives it
     HTTPS, `cf_bot --lobby` gives it netplay-kit's plain-HTTP client.
     netplay-kit's JSON did not build at the app's floor (macOS 14); asked in
     request 0002, fixed in netplay-kit #33 and pinned.
   - *The app's lobby* (`app/macos/lobby_window.mm`): the app opens on the
     lobby window: the lobby's address (remembered) and your name, the room
     list (Room, Players "1 of 4", Match "2 bots, first to 15, 10 min",
     Open/Full/Playing), New Room (name, people, bots, take-downs to win,
     minutes; checked before it is sent) and Join. In a room: its seats, who
     is ready, the Ready box and Leave Room. When everyone is ready the game
     window opens on the match; after its end screen, or if the connection
     goes, the lobby window comes back. File > Connect to a Server Directly
     (Cmd-D) keeps the old address-and-token way, for `cf_server`. What the
     window shows and checks is shared C++ (`lobby_view.hpp`), tested on
     Linux (`tests/lobby_view_test.cpp`).
   - *Tested:* `tests/lobby_test.cpp` (netplay-kit's lobby and game server and
     two GameClients in one process, to the result), `scripts/lobby-e2e`
     (the real programs over loopback).
   - *Measured:* behind netplay-kit's game server (`cf_loadtest --hosted`)
     the bytes on the wire are within 3% of cf_server's own host (its extra
     acknowledgement packets are mostly absorbed by the traffic).
   - `cf_server` (one endless match, a shared token, no lobby) stays for
     trying the game without a lobby and for the load tests.
   **Lobby deploy built:** the stack runs netplay-kit's lobby (with the home
   page, `site/site.json`) and `cf_gameserver` from one image, as ledgefall's;
   the lobby on the node's HTTPS name (TCP 443), the game on UDP 7777. The
   shared match token goes: each seat of each match has its own token from
   the lobby.
6. **Your choices.** Boost (decision 2), the pickup projectile weapon
   (decision 4), the setting's look for a second level (decision 1), team
   deathmatch, characters (decision 6). Move the network mode to netplay-kit
   (done at milestone 5: the lobby and netplay-kit's game server).
   **Boost built** (decision 2, B):
   - *How it plays:* hold Shift for a jetpack push upwards: from the ground
     it lifts off, in the air it climbs at up to 5 m/s (gravity is 20 m/s^2,
     the push 34). A full tank is 1.5 s of pushing, about 6 m up from the
     ground; it refills on the ground in 1.5 s, and is full at every
     respawn. While a jump is still rising faster than 5 m/s the boost waits
     and burns nothing, so jump-then-boost reaches highest (about 8 m).
   - *Seen:* a jetpack on every suit's back, with an orange flame while it
     pushes; your own fuel as a blue bar above the health bar.
   - *Levels:* the box room's walls go from 4 m to 12 m, above what a jump
     and a full tank reach from the raised floor. Any player more than 50 m
     below the floor (a gap in a level, a way over a wall) is put back at
     their spawn point, by the simulation itself, so the client predicts it.
   - *On the wire* (protocol version 6): your own update carries your fuel
     (7 bits, so prediction agrees exactly); everyone else's carries one
     "boosting" bit, sent only when it changes. Measured: +2% on the bytes
     the server sends each player (1292 against 1268 B/s at 8 players,
     6707 against 6583 at 64); nothing more upwards (the boost is a button
     bit that was already sent).
   - *Not yet:* the server's bots do not boost, and the boost has no sound.
   **Pickup plasma launcher** (decision 4):
   - *Trial rules:* walk over the launcher on the raised floor to add it
     without switching. It returns after 15 seconds. Unlimited direct hits
     only, no splash or head bonus. You return with just the rifle after
     going down. Bots switch to plasma when they collect it.
   - *My trial controls and tuning:* 1 for rifle, 2 for plasma, brackets
     around the selection. The closest eligible player within a metre gets
     the pickup. A bolt travels at 24 m/s for up to two seconds, does 60
     damage and leaves a 0.6 s wait even if you switch. The server tests its
     path against walls and players each step. Only the rifle rewinds.
   - *Protocol 7:* clients repeat their requested slot with each input. The
     server checks ownership and sends the inventory, available pickup,
     other players' selections and live bolts. The client shows a flash and
     plays a sound immediately, then draws bolts between server updates.
     Both the Mac and server need this version and the updated level.
7. **Scale.** "Send only what is near" and less frequent updates for distant
   players, built when the 64-player numbers call for it; several matches per
   server process.

## What I need from the owner session

- Answers to the decisions above (or "all picks").
- At milestone 3: the infra side of the deploy (`deploy/stack/README.md`,
  "What the host has": host.conf, `tag:cosmic-frontier` with UDP 7777, the
  keys, the runner labelled `cosmic-frontier-prod`), and two Macs to try it
  on.
- At milestone 5: netplay-kit's change to host a non-rollback match (request
  0001, done in netplay-kit #31), and its JSON building for macOS below 26
  (`docs/requests/0002-netplay-kit-json-on-older-macos.md`), taken to that
  project's agent.
- Not blocking, found at milestone 2: netplay-kit's transport sends an
  acknowledgement-only packet each time it is updated after receiving
  anything, so a server that receives 60 input packets a second from a player
  and sends 30 updates sends that player about 90 packets a second. Asked of
  netplay-kit: an optional ack delay (for example, send an ack on its own only
  when nothing else has gone to that peer for 30 ms, otherwise carry it in the
  next packet), off by default so ledgefall is unchanged. It would cut this
  game's packets from the server by two thirds and its wire bytes at 8 players
  by about half.

## Not decided here

- Encryption of game packets and public hosting: netplay-kit's decision 0005
  defers it; this game follows (decision 8).
- Reconnecting to a running match: netplay-kit's reconnect design (its PR #29)
  is open; this game will follow its policy (decision 0006: the seat is held,
  play never pauses).
- Voice chat, accounts, progression, cosmetics: not asked for.
