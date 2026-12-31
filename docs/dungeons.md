# Dungeons

A dungeon is made from a seed, inside a box of the world called its envelope. The same seed and envelope always give the same dungeon. The scripts in `assets/dungeon` decide where the envelope is, what stands outside it (`outside.luau`), and everything inside it, in three steps:

1. A plan is grown: which rooms there are, and which passages join them (`plan.luau`).
2. The plan is fitted into a lattice. Each room gets a design, a place and a rotation, and each passage gets a route (`layout.luau`).
3. The air, the parts and the objects of each room and passage are listed (`level.luau`).

`src/dungeon` runs the scripts and cuts what they return out of the rock.

Every dungeon in the world is an object of the kind `dungeon`, and its value `plan` says how it is made. Its script, `assets/kinds/dungeon.luau`, has the functions that make its ground ([world.md](world.md) says what the engine asks of them). There are two plans, listed in `kinds.luau` with the size of the envelope and the function that makes the rooms. A new one needs an entry there and a rule in `assets/planner.luau` for where it goes, but no C++. The plan `random` is for small dungeons, whose rooms and connections grow from the seed, as described below. The plan `crypt` is made by hand (`crypt.luau`), with 25 rooms and a larger envelope. Its rooms, connections and locks are always the same, but where they are and who guards them depends on the seed. [dungeon-reasons.md](dungeon-reasons.md) says what a crypt is. A third kind, with rooms around a chasm, was taken out again ([stacked-dungeons.md](stacked-dungeons.md)).

## The scripts

- The function of a plan takes a request (`lattice.Request`) and returns the rooms (`Level` in `assets/types/dungeon.luau`). All positions are in cells from the envelope's lowest corner, so a script does not know where in the world the dungeon is.
- The envelope's entrance is in its west face, three floors below the top. The way out is a portal, which leads to the ground beside the cutting.
- Every machine has to make the same dungeon. So the scripts get their random numbers from the request, and can only use the same approved functions as the simulation's scripts (see [simulation.md](simulation.md)).
- `dungeon::Generator` runs them. It is made from one set of scripts, and any thread can use it: it has a Lua state for each thread that uses it at the same time, and a dungeon may be made in any of them. So a script must not remember anything from one dungeon to the next.
- `--scene made:PLAN:SEED` shows one by itself, on a level field (`Generator::make_alone`).
- An error in a script ends the program, because a dungeon that is missing on one machine cannot be played.
- They can be replaced while a world runs, like the other scripts. Every dungeon near a player is then made again, and one that comes out different is put right ([world.md](world.md)).

## When a dungeon is made

Most dungeons take about a millisecond, but a few take fifty or more, which is too long for one tick. So the host and the clients make them in the background (`game::PlaceMaker`), before they are needed:

- **A new place** is placed one second after the planner chooses it. The host tells the clients at once (`PlaceComing`), so they have that second too. The delay is a number of ticks, so it does not depend on how fast a machine is.
- **A saved place** is made when a player is within four columns of it. Clients are told one column before it is in a part that they hold.
- **Each one is made once** in a program (`game::SharedPlaces`). The simulation stands on it and the view draws it, and in a game played alone the host uses it too. It is forgotten when nobody uses it any more.
- **If it is not ready in time**, the game waits for it. Otherwise players could fall through floors that are not there yet. This happens when a player joins or is moved to a place inside a dungeon.

## Plans

- A plan has no positions or sizes. It starts as the smallest plan, a start room with a passage to the goal room, and grows by rules that are picked at random:

  | Chance | Rule |
  |---|---|
  | 3 in 10 | Insert a room into a passage. |
  | 2 in 10 | Add a side room that leads nowhere else. |
  | 1 in 10 | Replace a passage with two ways around, each through its own room. |
  | 2 in 10 | Add a drop from a room to one closer to the start. |
  | 2 in 10 | Lock a passage, and put its key somewhere. |

- A passage is open, and can be walked both ways, or it is a drop, which only goes down.
- A passage can also be barred. Its door has no key and only opens from inside the passage, so it counts as going one way, from the other end. Only the crypt has one.
- The goal has the way out in it. It has one passage, which leads into it, and nothing is beyond it.
- Each lock has one door and one key, and a key opens no other door. A baddie carries the key 3 times in 10, but never in the first room. Keys are kept once picked up. The door is at the passage's first room. From the other side it opens without the key.
- A lock goes on a passage that the player must take to reach the goal, if there is one. Its key lies somewhere that can be reached without it: half the time in a new side room, and otherwise in a dead end, if there is one. It avoids the rooms next to its own door, if possible.
- A plan is solvable if the goal can be reached from everywhere that the player can get to, with whatever keys they may have picked up or left behind. So there is no way to get stuck, not even when the doors lock again behind them ([simulation.md](simulation.md)). This is checked by going through every room with every set of keys.
- A plan made by hand can also name the designs that suit a room, give rooms a chest or a bind point, and ask for a layout with no room lower than the goal.
- A rule is undone if the plan is no longer solvable, or no longer has a tour: one walk that takes every passage and ends at the goal.

## The lattice

- The envelope is divided into columns of 20 m by 20 m, and floors of 4 m. It must have at least two columns from west to east, one from north to south, and five floors.
- A room takes up a block of the lattice. A bend in a passage takes its own floor and the one above, and a ramp takes three floors in the columns at both its ends. Nothing else can use those floors, but other floors of the same column are free.
- Rooms are placed one by one, outwards from the start. Each has a doorway that faces a doorway of a room already placed, on the same floor or one up or down. Going down is more likely than going up.
- The other passages close loops. Each gets its route as soon as both its rooms are placed, while there is still space between them. It has as few bends as possible.
- After each room, every room must still have enough doorways with space in front of them for the passages to come. If it does not, or if a passage finds no route, the room is taken back and put somewhere else.
- One ramp in four has a boulder trap ([simulation.md](simulation.md)). They are chosen last, so the rest of a dungeon does not depend on them.
- A drop comes out 4 m up the wall of the room it leads to, which is too high to jump back up.
- An attempt ends after two placements for each room and six more, because starting over is faster than trying every way to go on from a bad start. If a plan does not fit after 24 attempts, another is made with fewer rooms. After eight plans, the smallest plan is used. About 98 in 100 dungeons get their first plan.
- Failed attempts are made again each time, because only the seed is saved. Half of the crypts take less than 7 ms with all of their attempts, and the slowest of 150 took 50 (2026-12-27).

## Room designs

Rooms are designed by hand (`rooms.luau`), in cells from the north-west corner of the lowest floor. A design has:

- **Air and parts:** boxes of air that do not overlap, and what stands in them.
- **Doorways:** each in the middle of a column's side, on a floor of the lattice, at least 9 cells in from the edge of the block. That leaves room for a ramp with some level floor at both ends.
- **Paths:** the cells that lead from each doorway to the hub, a place to stand in the room. They cross whatever the room has in it, and must work in both directions.
- **Keys:** cells where a key can lie, which can be reached in a straight line from the hub.
- **Spawners:** cells where a spawner of baddies can be. Each room but the start gets at least one, and the seed decides how many of the rest are used.
- **Chest:** the place of the chest in a goal room, beside the exit. In other rooms a chest stands where the first key would lie. Plans grown from a seed have one in each dead end without a key.
- **Gold path:** for a goal room, the cells from the hub to the plinth where the exit stands.

A design is common if any plan can use it. The others, such as the gallery, are only for plans that name them.

## Outside the envelope

What is outside the envelope depends only on the envelope, not on the seed. So the surroundings can be made before anyone knows what is inside. The entrance is always in the middle of the west side, on the third floor from the top.

- **In a field:** a dungeon without land gets rock all around, a field on top, and a trench with a ramp down to the entrance. The rock outside the envelope is made as separate pieces.
- **Under the land:** a `Cutting` leads down to the entrance. It is 4 m wide and open to the sky, with a ramp, a floor of stone, and walls that follow the height of the ground. The surface of the land above it has to be removed (`Land::holes`).

The exit is a portal in the goal room, which is one of the dungeon's objects. It stands upright on a plinth, and leads to the ground outside, near the entrance.

It can also be tilted. `TILTED_EXITS` in `assets/dungeon/level.luau` is the percentage of dungeons where it is, which is 0 for now. The test ground shows what these look like (see [running.md](running.md)). There are two sorts, and their way out is 0.4 m above the ground, to leave some space to stand up:

- An askew doorway on the plinth, which leans by up to 35 degrees and is rolled by 20 to 75. It is turned around its middle, so one can walk straight in.
- A hole in the floor, with the portal flat over a pit of 1.5 m. That is as deep as it can be without reaching the rooms below, and just deep enough to go through. It is only for a goal on the floor of its room, and is chosen in two of three of those.
