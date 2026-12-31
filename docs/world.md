# The world

`src/world` says where things are and what they are made of. `src/places` finds room on the land for places, and keeps the places that have been placed.

## Coordinates

- One unit is one metre. x runs east, y runs up and z runs south. Sea level is y = 0.
- A float cannot cover the whole world precisely, so a `Position` has two parts: a sector, as integers, and an offset into that sector, as floats. A sector is a cube of 256 m a side. Within one, a float is precise to 0.015 mm, wherever the sector is.
- The home sector is (0, 0, 0), at the middle of the world. The world grows from there in every direction.
- The world wraps around east to west and south to north, after 131,072 sectors (33,554 km). It does not wrap up and down. Positions always use the sector number closest to home, and `get_offset` always goes the short way round.
- The arithmetic gives the same results on every machine. It uses integers, and floats that are only added, subtracted, floored and scaled by powers of two.

## The grid

A grid of cells, half a metre a side, helps with building: things that are a whole number of cells in size, and placed on the corners of cells, fit together. Cell (x, y, z) goes from its own corner to the corner of cell (x + 1, y + 1, z + 1). Pieces do not have to follow the grid.

Heights of the ground are finer. They are counted in steps, 256 to a metre.

## Pieces

- The world is built of pieces. A piece is a solid shape with a position, a rotation and a size. Pieces can go anywhere and may overlap.
- There are two shapes: a box and a ramp.
- What a piece looks like and what it collides as are both made from the same corners.
- A rotation is a quaternion of integers that need not have length one. That makes it the same on every machine, and exact for quarter turns.
- Pieces are handled in chunks, cubes of 16 m. A piece belongs to the chunk that has the lowest corner of its bounds.

## Spaces

Pieces say where the world is solid. A space says which air belongs together as one place, such as a room or a passage. Nothing collides with a space. It answers "where am I?", for example for the camera. Everything in no space is under the open sky.

## Portals

A portal is a doorway in the air, 2 m wide and 3 m high. Whatever goes through it, from either side, comes out somewhere else at once. It works in one direction: there is no doorway at the other end, unless another portal is placed there. What goes through keeps its place relative to the doorway, turned by the difference between the orientations of the two sides. Both can be any, so a portal can lean, or lie flat as a hole in the floor. Speed and spin turn too: whoever falls into a hole can come out of an upright doorway, moving forwards. A portal is an object, so scripts can make, move and remove one (see Objects in [simulation.md](simulation.md)).

## Places

- A place is the ground that an object brings with it. The game has one kind that does: a `dungeon`, with a cutting that leads down to its rooms and a tower that can be seen from far away. The planner makes such objects (`Host::add_place`).
- A kind brings ground if its script has more functions (the type `Ground` in `assets/types/dungeon.luau`). `get_claim` says how much ground a plan needs, and how high it stands. `get_outside` gives what stands outside, and must be quick. `get_inside` gives the rooms, and may be slow. A place needs no rooms: without a box for them, `get_inside` is not asked. The engine knows nothing of towers or ways down: `assets/dungeon/outside.luau` makes those.
- The place is known by the object's id. The object lies on the ground at the lowest corner of what it claims, never moves and stays for good. Its plan, its seed and the size of its claim are among its values, with whatever `get_outside` returns for it, such as where its exit is.
- The script measures the land through the functions it is given (`dungeon::Ground`): the height at a point, the lowest and highest of the surface over an area, and whether rock walls cross it. All positions are in cells from the object, so a script does not know where in the world it is.
- `find_rooms` looks for level, unoccupied rectangles of land. `SpotSearch` does this for each plan that the planner asks for, with the size from `get_claim`, and adds what the planner needs to choose between them. `get_outside` then fits the place into the rectangle, or returns nothing if the ground there is unsuitable.
- All of this depends only on the land and on the placement, so every machine finds the same rooms and makes the same places.
- The object may be asleep while its ground is needed, for a tower that is seen from afar for example. So the host keeps and saves a copy of the values that the ground depends on, the place's `Placement`: the kind, the plan, the rectangle and the seed. The way down, the tower and the dungeon are worked out from those each time.
- The rectangle is claimed: whatever comes first has it, and nothing else is placed there. A script that puts anything outside its own claim stops the program. The corner of a claim is on a multiple of 8 cells, so that a script can line up its holes with the blocks of the land.
- The object is there at once, and its ground a second later, when everyone has made it. Then the host tells the partitions of the objects inside.
- **A place can change,** because other scripts make it differently, or the land under it is different. The host notices whenever it makes the ground of a place: it saves a hash of everything the scripts gave (`game::make_place_hash`), and compares. If the hash is the same, nothing happens, and whatever is there stays. If not:
  - The objects that the place put there are replaced. Each has `making`, a number from that hash, so the partition's script can tell the old ones (`place_made` in `assets/kinds/partition.luau`). What they made goes with them.
  - Players and lying objects that are now lost there are put at the nearest free spot (`places::find_free_position`). Everything else is left where it is, so a small change is a nudge at most.
  - The place's own object is told the values that `get_outside` now gives.
- This happens when someone next comes near, so it covers a world opened with other scripts as well as scripts replaced while it runs.
- **Lost** means, on the ground that a place claims: inside one of its solid pieces, or under the land and in none of its rooms. The nearest free spot is in a room, beside what stands in the open, or on the land straight above. If there is none, it is the place's entrance.
- **A player who arrives somewhere lost is put at the nearest free spot too** (`Host::move_lost_players`). The host looks whenever a character has travelled: when it joins, comes through a portal, or goes back to a position that it remembered, such as where it used a bind point. So a remembered position stays usable when the place around it changes.
- A place is seen from 50 times the height that its script claims, up to 4 km: 2.1 km for a dungeon's tower. Within 256 m a client gets all of it.
- Places are loaded when someone comes near or when they are asked for by id. Opening a world loads none. A loaded place has only its `Placement` until its dungeon is needed (see [dungeons.md](dungeons.md)).

## The planner

`assets/planner.luau` decides what is placed near players, and where new players start. Only the host runs it, and it keeps nothing between turns. `assets/types/planner.luau` lists what it can use.

- `step` is a player's turn, about once a second. It can search the land for spots, ask if one can be walked to, and place an object there that brings its ground.
- `start` returns where a new player starts. The host waits for it, and what it places is there at once. The engine has no opinion on where that should be: it offers positions on the map, the height of the ground, a free position beside another player, random numbers, and what `--start` says.
- It reads objects as the scripts of kinds do, but cannot change them. `player.character` is the player's character, and `place.object` the object that brought a place. An object has values only while it is awake, as a character always is.
- **Progress is kept on the character.** A dungeon sends the character a message when it goes in, and `assets/kinds/shared/visits.luau` keeps a list of them as a value of the character, which the planner reads. The engine knows nothing about it.

## Trails

- A player's trail is a list of stays. A new stay starts when their feet are more than 20 m from where the last one started. Which way they looked is not recorded, so they count as having looked in every direction.
- A tall thing that appears where a player had a clear view would be noticed. `get_noticed_seconds` measures that: for how long its top was in sight, from close enough that it takes up at least one degree of the view.
- Older seconds count for less: half after each hour of play, and nothing after eight hours. A stay that ended longer ago than that is dropped from the trail. Where a player is now counts for a great many.
