# cosmic-frontier: the owner's brief

This file is fixed. It records what the owner asked for and chose. The design
(`docs/design.md`) is the designer's and answers to it.

## The request

The owner, 2026-12-11:

> i'd like to create a 3d fps computer game. is that something we should do on
> top of the existing netplay infra? and do we have a physics engine for this?

He was told that [netplay-kit](https://github.com/scshafe/netplay-kit)'s
transport, lobby, home page, match tokens, game server and Docker deploy can
be reused, that its rollback netcode suits a small fighter and an FPS would
want a second, server-owned mode beside it, that
[fighter-physics](https://github.com/scshafe/fighter-physics) is a 2D engine
and no 3D physics exists here, and that
[Jolt Physics](https://github.com/jrouwe/JoltPhysics) (MIT, C++) is the
recommended engine. He was asked three questions (which computers, how many
players, a playable game soon on an existing engine or his own technology) and
answered:

> 1. the server should run on linux. but this will be an online playable game
>    so my friends can all play togehter
> 2. let's say up to 8. but I want to prioritize efficiency because I'd like
>    to potentially scale it down the line and make it much more
> 3. building it myself, no rush on timeline

Then, to which computers his friends play on, the project's name, and public
or private:

> 1. macos
> 2. cosmic-frontier
> 3. public

## Fixed points

- **A 3D first-person shooter, played online.** His friends join the same
  match from their own computers.
- **Players use Macs.** The game client runs on macOS.
- **The server runs on Linux.**
- **Up to 8 players in a match to begin with.**
- **Efficiency comes first.** He wants to be able to raise the player count
  far beyond 8 later. Bandwidth and server work per player are design
  constraints from the first milestone, not a later optimisation.
- **His own technology.** Custom C++, not an existing game engine. There is
  no deadline.
- **Public, MIT.** The name is `cosmic-frontier`.

## Not decided

He has said nothing yet about any of these. The design asks him; it does not
assume.

- the setting and look (the name suggests space; he has not said so);
- game modes, weapons, movement style (grounded, jetpack, low gravity) and
  what makes a match fun;
- mouse and keyboard, controller, or both;
- whether the player characters come from his animation library (a private
  project of his whose characters carry skeletal animation and export as
  USDZ) or are made here;
- whether the server-owned netcode mode lives in netplay-kit from the start
  or is proven here first and moved;
- where the server is hosted and how friends outside his network reach it.

## What it must get right

These are the owner session's points, not the owner's words. The design may
argue with any of them, in the open.

1. **The server owns the match.** Clients send inputs; the server decides
   positions, hits and scores. Friends today, strangers possibly later: a
   client is never trusted with an outcome.
2. **It must feel immediate.** A player's own movement and aim respond at
   once (prediction and reconciliation), other players move smoothly
   (interpolation), and a shot that looked like a hit on the shooter's screen
   is judged fairly (the server rewinds to what the shooter saw, within a
   limit).
3. **Efficiency is measured, not claimed.** Budgets for bytes per player per
   second and server time per tick, measured in CI with headless bots at 8
   players and at a much larger count, and reported when they move. Design
   the snapshot format so it can later send each player only what is near
   them; do not build that before it is needed.
4. **One simulation, two platforms.** The game's rules and movement are
   shared C++ that builds and is tested on Linux and macOS. Only the client's
   window, rendering, input and audio are macOS-only, and they sit behind an
   interface so another platform stays possible.
5. **Do not write what exists.** Physics is Jolt, pinned to a commit.
   Transport, lobby and deploy are netplay-kit. A change that belongs in
   netplay-kit is a PR there. The renderer, the level format and the asset
   pipeline are this project's own work; say how small the first versions
   can be.
6. **Playable early, in small steps.** The first milestone that matters is
   two players walking around one box-shaped level and seeing each other
   move, over the real network path. Shooting, then a match with a score,
   come after.
7. **Bots from the start.** A headless bot client is how the netcode is
   tested, how load is measured, and how a match is filled.
8. **Original work.** No assets, levels, names or characters from an existing
   game.
