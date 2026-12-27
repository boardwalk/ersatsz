# The world

`src/world` says where things are and what they are made of. `src/places` finds room on the land for sites, and keeps the sites that have been placed.

## Coordinates

- One unit is one metre. x runs east, y runs up and z runs south. Sea level is y = 0.
- A float cannot cover the whole world precisely, so a `Position` has two parts: a sector, as integers, and an offset into that sector, as floats. A sector is a cube of 256 m a side. Within one, a float is precise to 0.015 mm, wherever the sector is.
- The home sector is (0, 0, 0), at the middle of the world. The world grows from there in every direction.
- The world wraps around east to west and south to north, after 131,072 sectors (33,554 km). It does not wrap up and down. Positions always use the sector number closest to home, and `get_offset` always goes the short way round.
- A `SectorId` packs a sector into 64 bits, 21 for each axis.
- The arithmetic gives the same results on every machine. It uses integers, and floats that are only added, subtracted, floored and scaled by powers of two.

## The grid

A grid of cells, half a metre a side, helps with building: things that are a whole number of cells in size, and placed on the corners of cells, fit together. Cell (x, y, z) goes from its own corner to the corner of cell (x + 1, y + 1, z + 1). Pieces do not have to follow the grid.

Heights of the ground are finer. They are counted in steps, 256 to a metre.

## Pieces

- The world is built of pieces. A piece is a solid shape with a position, a rotation and a size. Pieces can go anywhere and may overlap.
- There are three shapes: a box, a ramp, and a block of ground. The top of a block of ground has a height for each corner, so that blocks side by side form an unbroken surface. It is two triangles, split along the diagonal that makes a ridge, not a valley, so that the block is convex.
- What a piece looks like and what it collides as are both made from the same corners.
- A rotation is a quaternion of integers that need not have length one. That makes it the same on every machine, and exact for quarter turns.
- Pieces are handled in chunks, cubes of 16 m. A piece belongs to the chunk that has the lowest corner of its bounds.

## Spaces

Pieces say where the world is solid. A space says which air belongs together as one place, such as a room or a passage. Nothing collides with a space. It answers "where am I?", for example for the camera. Everything in no space is under the open sky.

## Portals

A portal is an upright doorway in the air, 2 m wide and 3 m high. Whatever goes through it, from either side, comes out somewhere else at once. It works in one direction: there is no doorway at the other end, unless another portal is placed there. What goes through keeps its place relative to the doorway, rotated by the portal's turn. The doorway can face any way along the ground, and the turn can be any angle. A portal is an object, so scripts can make, move and remove one (see Objects in [simulation.md](simulation.md)).

## Sites

- A site is a dungeon underground, with a cutting that leads down to it and a tower that can be seen from far away.
- `find_rooms` looks for level, unoccupied rectangles of land. `SpotSearch` does this for each kind of site, and adds what the planner needs to choose between them. `make_site` then fits a site into a room, if the ground there is suitable.
- All of this uses integers and depends only on the land, so every machine finds the same rooms and makes the same sites.
- Each placed site has a number that is never reused. What is saved is its `Placement`: where everything is, and the seed of its dungeon with the attempt that worked. The dungeon is made again from those each time, inside the saved envelope, so newer rules for dungeons still fit the site.
- Sites are loaded when someone comes near or when they are asked for by number. Opening a world loads none. A loaded site has only its `Placement` until its dungeon is needed (see [dungeons.md](dungeons.md)).
- Placed sites can be changed and removed, so the world depends on what has been done to it, and not only on the map.

## Trails

- A player's trail is a list of stays. A new stay starts when their feet are more than 20 m from where the last one started. Which way they looked is not recorded, so they count as having looked in every direction.
- A tall thing that appears where a player had a clear view would be noticed. `get_noticed_seconds` measures that: for how long its top was in sight, from close enough that it takes up at least one degree of the view.
- Older seconds count for less: half after each hour of play, and nothing after eight hours. A stay that ended longer ago than that is dropped from the trail. Where a player is now counts for a great many.
