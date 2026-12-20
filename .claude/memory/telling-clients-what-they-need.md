---
name: telling-clients-what-they-need
description: 2026-12-20: a client is to hold only the groups of awake columns its characters are in; the user's decisions (groups not the band, simulation first, far side of portals included), why groups are exact, the protocol worked out, and how far it is built
metadata:
  type: project
---

The hole (the user, 2026-12-20: "one of our bigger holes -- not limiting what we send to clients to what they need"): every client is told every character's input, every change, every camera, every site, and simulates the whole world.

**The user's decisions, 2026-12-20**
- Order: "doing the simulation first seems like the smart thing. otherwise looks good." So the simulation's part before cameras and sites.
- Groups now, the band of copies only if a chain of players ever shows as a cost: "yes".
- A client's set includes the far side of portals near its characters: "yes ... you should be able to see what's going on on the other side of a portal."
- They asked whether things keep their range ("at least 100m?"): yes, a rule sees its own column and the eight round it, 256 m at least each way.

**Why groups are exact** (read from the code that day)
- `Turn::near` stops at the thing's own column and the awake columns beside it (`Things::beside`); a column is awake only within one column of a player's character, or for the tick its partition is told something.
- Characters touch within a metre. Everything else a turn asks (said, given, made, destroyed) lands as the tick ends.
- So a connected group of awake columns (8-neighbour) reads nothing outside itself within a tick. A client holds the groups its characters are in.

**Protocol I worked out (mine, not gone over with the user point by point)**
- Before the host steps tick t+1: work out the columns that will be awake, their groups, and each client's set (groups of its characters, plus groups at the far side of portals near them).
- A tick told to a client: columns leaving; changes done between ticks that read and write only columns it held; columns given whole (entering its set, or written by a change it could not be told); what the tick's beginning brings (a column waking with its things, an id range granted); the inputs of characters in its set; then, after the step, columns given whole again that were written from outside its set during the tick (something said across groups, a character through a portal); and a hash of its set.
- "This column is now exactly this" is the one mechanism for everything that crosses a set's edge.
- Id ranges are granted by the host alone and told; followers run no allocator.
- A follower with no character holds nothing.
- Sites are still told to everyone (they are small as bytes; making them is the cost): the step after, with cameras.

**Built 2026-12-20 (the simulation's part; uncommitted when written)**
- `sim::Whole` (a column whole: `ColumnThings` and the characters over it), `Simulation::put/drop/whole/occupied/waking/crossed`, a hash per column (`hash(column)`, `hash(columns)`; `hash()` is of every occupied column), ids granted by the host and told (`Granted`; followers call `given_ids()`).
- A turn may change, give to, hold with or make only what is over its own column or one beside it (`Things::can`): without that a turn that touched something far off would be refused on a client that does not hold it, and the rest of the turn with it. What it says may go anywhere (`crossed`).
- `session::Ticked` is leaving, changes, given, coming, begins, inputs, rules, after, hash; `Began` is tick, holds, parts. `Server::did(change, touched)`: the game says which columns each change touched; `Game::parts(players)` says what each client holds (`Host::parts`: groups of `waking()`, and the group at the far side of any portal whose doorway is within a column of a character).
- A change is told only if every column it touched was and is the client's and none of them is being given whole; otherwise the client's columns among them are given whole. A column with only something said to its partition counts as occupied (it was lost otherwise).
- `session::kBuild` 11, recordings `11`, `CHECK_CHECKSUM` `2f15af89857f5aac`.
- Checks: `checks_parts` in `ersatsz-hostcheck` (two clients apart, together, the far side of a portal, through it, and a far client looking ahead through all of it). The check's followers follow as the first client, whose players they are; one with no player holds nothing. Run 25 times over with no failure: when a site is placed depends on the clock, and that found two faults.
- Still to do: cameras and sites to those near only; the measure of what it saves on the wire with players apart.

**Not done by this design:** a chain of players each within three columns of the next is one group; a far side that is at rest has nothing going on to see until someone is there (already in issues.md: what is seen through a doorway is only what is loaded).

Related: [[sim-architecture]], [[things-and-partitions]], [[play-modes-architecture]], [[world-is-the-world]].
