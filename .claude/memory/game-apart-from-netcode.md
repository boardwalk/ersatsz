---
name: game-apart-from-netcode
description: 2026-12-18, the user wants what is specific to the game kept apart from the machinery that simulates and replicates; flag leaks in issues.md as they are found, restructure after the netcode steps
metadata:
  type: feedback
---

**Names since 2026-12-23** (`docs/session.md` explains sessions; what follows below uses the older words): `Ahead` → `Predictor`; `Hosting`/`Joining` → `HostTransport`/`ClientTransport` (`session/transport.*`); `Lag` → `LaggedLink`; `Reading` → `MessageReader`; `Link.asked/told` → `to_host/to_client`; `wire_of`/`asked_of` → `encode_message`/`decode_client_message`; `session/said.h` → `messages.h`, `kept.h` → `encoding.h`. `session::Game` is `set_server`, `get_simulation`, `add_client`, `remove_client`, `handle_message`, `collect_follower_changes`, `find_parts_in_reach`, `add_inputs`, `get_rules`, `finish_tick`. The server's `tell` → `send`, `seat`/`unseat` → `assign_seat`/`clear_seat`, `did` → `add_change`, `hear` → `receive_messages`, `tick` → `run_tick`.

On 2026-12-18, agreeing to go on to step 5 (b) of [[play-modes-architecture]],
the user wrote that where gameplay-specific things are not abstracted
from "this infrastructure for simulating and replicating the simulation",
we should flag those: "Ideally, the core of this would only need to
assume a few things about the game design." Reading the code, they were
"not quite sure we have ... a clean cut interface", and said it is
something to "flag as issues as we go and maybe restructure or refactor
after we're done with this netcode stuff".

**Why:** the simulate-and-replicate core should stand on a few
assumptions about the game, so that game rules can change without
touching it.

**How to apply:** while building the netcode, keep new machinery from
reaching into game specifics where that is cheap (my reading), and
record every place where game rules and the machinery are mixed in
issues.md, under its own heading, rather than restructuring now. Propose
the restructuring once steps 5 to 7 are done; do not start it unasked.
See [[sim-architecture]] and [[discuss-before-reworking]].

**Restructured 2026-12-19, at the user's asking** ("as we are actually building the game and we're done with the infrastructure of the engine, we should basically not have to change the netcode"). The user took my four defaults: one seam header of names, accounts on the game side, the simulation's inside split after, and the names `session` and `game` (`host` and `remote` are gone as modules).

- **The seam** is `src/game/seam.h`, with `game/simulation_types.h` (what the machinery carries unopened: `Input`, `Inputs`, `Rules`, `Snapshot`, `Entity`, `Simulation`, `Change`, `Look`) and `game/encoding.h` (their codecs). `session::Asked` and `session::Told` are defined there as one flat variant each, the machinery's kinds (`session/said.h`: `Input`, `LookUpdate`, `Follow`, `FollowProgress`, `FollowStarted`, `TickUpdate`, `FollowStopped`, `SeatAssigned`, `SeatCleared`) and then the game's (`game/messages.h`). The machinery names only its own and passes the rest on.
- **Machinery** (`src/session`): `Link`, `Server` (clients, seats, when an input is taken, stepping, telling ticks, passing cameras on), `Replica`, `Ahead`, `Lag`, `Hosting`/`Joining`, and a wire that knows no kinds: each kind says its `kName` and its fields, read and written by `record/variant.h`.
- **Game** (`src/game`): `game::Host` implements `session::Game` (`run_by`, `simulation`, `came`, `went`, `asked`, `before`, `asks`, `rules`, `ticked`) and asks the server to `tell`, `tell_all`, `seat`, `unseat` and note what it `did` to the simulation. `game::Following` is the world as one that follows has it (level, sites, simulation, `change`, `step`, `restore`); `game::begins(told)` makes one from the world message; `game::Arrival` makes a level and sites whole again as they arrive as bytes.
- A site placed is a change that carries its placement (`SiteAdded{number, placement}`), so a tick depends on nothing told separately; `FollowStarted.before` is what a new follower does first.
- **The line is checked:** `build.py lint` runs `check_seam`, which fails if a machinery file includes a game header that is not one of the three, names anything of `sim::`, `world::`, `account::`, `store::`, `bot::`, `physics::`, `view::` or `render::`, or names a `game::` thing not in `SEAM_NAMES`. To add something the machinery must carry, add it to `game/simulation_types.h` and to `SEAM_NAMES`; to add a game message or change, add the struct with its `kName` and `describe`, put it in the variant, and the machinery is not touched.
- **To construct a host:** `session::Server host(game::create_host(level, world, map, bot, recipe))`.
- Step 4, the simulation's inside, was built 2026-12-19 ([[things-and-partitions]]): things and their rules are apart from the partitions; the player's character and portals are still in `sim/sim.cpp`.

