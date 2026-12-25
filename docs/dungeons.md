# Dungeons

`src/dungeon` makes a dungeon from a seed, inside a box of the world called its envelope. The same seed and envelope always give the same dungeon. There are three steps:

1. A plan is grown: which rooms there are, and which passages join them (`plan.h`).
2. The plan is fitted into a lattice. Each room gets a design, a place and a rotation, and each passage gets a route (`layout.h`).
3. The result is cut out of the rock and turned into a level (`generator.cpp`).

`first.h` is separate: a small dungeon placed by hand, which tests use a lot.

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
- The goal has the way out in it. It has one passage, which leads into it, and nothing is beyond it.
- Each lock has one door and one key, and a key opens no other door. Keys are kept once picked up. The door is at the passage's first room.
- A lock goes on a passage that the player must take to reach the goal, if there is one. Its key lies somewhere that can be reached without it: half the time in a new side room, and otherwise in a dead end, if there is one. It avoids the rooms next to its own door, if possible.
- A plan is solvable if the goal can be reached from everywhere that the player can get to, with whatever keys they may have picked up or left behind. So there is no way to get stuck. This is checked by going through every room with every set of keys.
- A rule is undone if the plan is no longer solvable, or no longer has a tour: one walk that takes every passage and ends at the goal.

## The lattice

- The envelope is divided into columns of 20 m by 20 m, and floors of 4 m. It must have at least two columns from west to east, one from north to south, and five floors.
- A room takes up a block of the lattice. A bend in a passage takes its own floor and the one above, and a ramp takes three floors in the columns at both its ends. Nothing else can use those floors, but other floors of the same column are free.
- Rooms are placed one by one, outwards from the start. Each has a doorway that faces a doorway of a room already placed, on the same floor or one up or down. Going down is more likely than going up.
- The other passages close loops. Each gets its route as soon as both its rooms are placed, while there is still space between them. It has as few bends as possible.
- After each room, every room must still have enough doorways with space in front of them for the passages to come. If it does not, or if a passage finds no route, the room is taken back and put somewhere else.
- A drop comes out 4 m up the wall of the room it leads to, which is too high to jump back up.
- An attempt ends after 20 placements, because starting over is faster than trying every way to go on from a bad start. If a plan does not fit after 24 attempts, another is made with fewer rooms. After eight plans, the smallest plan is used. About 98 in 100 dungeons get their first plan.
- The attempt that worked is saved and sent along with the seed, so that a known dungeon is made again without the failed ones. If the rules have changed and it no longer works, the attempts go on from there.

## Room designs

Rooms are designed by hand (`room_designs.cpp`), in cells from the north-west corner of the lowest floor. A design has:

- **Air and parts:** boxes of air that do not overlap, and what stands in them.
- **Doorways:** each in the middle of a column's side, on a floor of the lattice, at least 9 cells in from the edge of the block. That leaves room for a ramp with some level floor at both ends.
- **Paths:** the cells that lead from each doorway to the hub, a place to stand in the room. They cross whatever the room has in it, and must work in both directions.
- **Keys:** cells where a key can lie, which can be reached in a straight line from the hub.
- **Spawners:** cells where a spawner of baddies can be. Each room but the start gets at least one, and the seed decides how many of the rest are used.
- **Gold path:** for a goal room, the cells from the hub to the plinth where the exit stands.

## Outside the envelope

What is outside the envelope depends only on the envelope, not on the seed. So the surroundings can be made before anyone knows what is inside. The entrance is always in the middle of the west side, on the third floor from the top.

- **In a field:** a dungeon without land gets rock all around, a field on top, and a trench with a ramp down to the entrance. The rock outside the envelope is made as separate pieces.
- **Under the land:** a `Cutting` leads down to the entrance. It is 4 m wide and open to the sky, with a ramp, a floor of stone, and walls that follow the height of the ground. The surface of the land above it has to be removed (`Land::holes`).

The exit is a portal in the goal room, which is one of the dungeon's objects. It leads to the ground outside, near the entrance.
