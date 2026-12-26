# Stacked dungeons

A plan for a new kind of dungeon, from 2026-12-25. It goes beside the present kinds, so that they can be compared. The first step is built: one dungeon made by hand (`assets/dungeon/stacked.luau`), to play with `ersatsz --scene made:stacked`. The second is built too, a generator for small ones (`ersatsz --scene made:chasm:3`). Neither is placed in the world yet.

## The idea

The present dungeons are boxes with long passages between them. They do go up and down, but nobody notices, because no room can be seen from another one.

A stacked dungeon is built around a **chasm**: one large space, several floors high, with an endless pit at the bottom. The rooms lie around it and on top of each other, and open into it. The way through crosses the chasm several times, on different floors. So the player sees where they are going before they can get there, and later looks down on where they have been.

## What it is made of

**Rooms that touch.** The space is divided into cells of 8 m by 8 m, one storey high. A storey is 6 m, because 4 m would leave no space for the camera under a floor. A room takes one or more cells, not always in a rectangle, and can be two storeys high. Rooms next to each other share a wall, so most passages disappear.

**Joins.** Each shared wall or floor gets one of these:

| Between rooms side by side | Walk | See and shoot |
|---|---|---|
| Wall | no | no |
| Doorway, with or without a lock | yes | yes, while open |
| Wide opening | yes | yes |
| Window or low wall | no | yes |

| Between rooms above each other | Walk | See and shoot |
|---|---|---|
| Floor | no | no |
| Ramp | both ways | yes |
| Hole or ledge | down only | yes |

**Pieces in the chasm:**
- Walkways across it, 3 m wide, at different heights and crossing over each other.
- Balconies, where a room ends in the open.
- Ledges below a walkway, to drop down to.
- Pillars and broken walkways, which can be jumped.

**The pit.** It goes down into black. Whoever falls in dies: a character goes back to its bind place, and a baddie is gone. There is a bind point in the first room.

## Rules

- In fewer than 40% of dungeons, the main way needs a jump over the pit. In the others, jumps are for shortcuts and chests, because platforming comes second in dungeons.
- From the first balcony, the player can see the exit or the chest beside it.
- The main way enters the chasm on at least three storeys.
- Every baddie on a walkway can be seen from somewhere higher up, so the player can choose to shoot first or to walk in.
- Nobody can get stuck. The present check of plans, with its locks and drops, is kept.

## Falling and edges

- **The pit is an object** (`assets/kinds/pit.luau`). It takes all the health of a character that falls into it, removes everything else, and draws itself black. The engine knows nothing about it.
- **Baddies stop at an edge** with a drop of more than 5 m, or walk along it if that brings them closer. They can still be pushed in, once something pushes.
- **`ersatsz-measure`** knows that nobody can stand in a pit, so no way leads through one. It also counts jumps over a pit, and measures how much can be seen of other storeys and how soon the last room comes into view.

## The generator

The scripts are `assets/dungeon/chasm*.luau`. They work the other way round from the older ones: the chasm comes first, then walkways, and then a room wherever a walkway ends.

1. **The chasm** (`chasm_plan.luau`) gets one of six shapes: square, long either way, with a bend, two with a narrow gap between them, or with a tower in it.
2. **Rooms** are added one by one. Each starts from a side of an existing room that faces the chasm. A walkway goes from there to another side, perhaps with a turn or a slope to the next storey, and the new room is put at its end. Some are tall halls with a ramp inside, and some are right behind a wall of the room before.
3. **The goal** is on one of the two lowest storeys. It has one locked door, which opens onto the chasm. It needs one to three keys, and a baddie may carry one of them (`goals.luau`). The first is as far from the door as possible, and the others as far as possible from that, from each other and from the entrance. Each is in a room of its own.
4. **Shortcuts** join rooms that are far apart: more walkways, some with a gap to jump, side doors, a hole in a floor, and a pillar with a chest that only a jump leads to.
5. **Windows, pillars, crates and low walls** are added (`chasm_rooms.luau`). They stay clear of the lanes between the doors.

Everything from step 2 can be walked both ways, and the goal is the only room behind a lock. So nobody can get stuck.

An attempt is thrown away unless the goal's door can be seen from the first room, the main way uses three storeys of the chasm and is long enough even for someone who drops down wherever they can, and there is at least one shortcut. Some dungeons take hundreds of attempts, but the number of the one that worked is saved.

Not built: a jump over the pit that the main way needs, wide openings between rooms, and chasms that do not reach through all storeys.

## Steps

Each step can be played, and is compared with the one before on a page of pictures.

1. **One chasm made by hand.** Built: eight rooms and the chasm on four storeys. It is the same for every seed. It is there to find out whether this is fun and readable, and whether the camera copes with a walkway overhead.
2. **The generator** for a small one. Built, to be played. The next section has how it works.
3. **More pieces and room shapes,** wherever the pictures are grey.
4. **Larger ones,** up to an hour, with the signpost. Then decide which old kinds go.

## Signs that it works

These are guesses to compare with, not targets to tune for. Playing it decides.

| | Small dungeons now | Hoped for |
|---|---|---|
| Fighter's time in passages | 55% | below 20% |
| Dungeons with another way worth taking | 7% | more than half |
| Baddies that can be shot safely | 33% | more than half |
| Rooms that look new in the fifth dungeon in a row | 6% | a third |
