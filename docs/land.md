# The land

How `src/land` makes ground. `ersatsz-mapgen` makes the map offline: see [terrain-generation.md](terrain-generation.md). [land-drawing.md](land-drawing.md) explains how the ground is drawn.

Everything here uses integers, so the ground is the same on every machine, in whatever order it is computed. Unless a comment says otherwise, heights are in steps above sea level, distances are in cells, and fractions are in 65,536ths.

## The map (`map.h`)

A map has the data that cannot be computed from nearby. For each square of a grid that wraps around the world, it has:

- `heights`: the height of its water in metres. Zero or less is sea.
- `down`: which of the eight neighbouring squares its water flows to. At the bottom of a hollow, that is uphill towards the outlet.
- `relief`: the height of the ridges above the water, in tens of metres.
- `shaped`: whether water, ice or sediment shaped the ground.
- `raised`: the height that the top of the old rock would have without erosion, in metres. The beds are measured down from it.
- `cover`: how far down from there the rock has beds, in units of 50 metres.
- `sediment`: the depth of the sediment on the rock in metres, where 255 means that or more.
- `rain`: the rain in a year, in fiftieths of a metre.

It also has the rivers, as nodes that each lead to the next, and the lakes. The file is a list of named sections. Unknown sections are skipped.

The water of a square is up to 0.2 of a square away from its middle, so that rivers do not follow the grid. The limit is a quarter. Two streams without a common square are at least 0.7 of a square apart when drawn between the middles of squares, so below that limit they cannot touch.

`find_map_faults` lists the problems of a map. In a correct one, all water reaches the sea without loops or crossings, rivers flow downhill and gain water, and the heights are as smooth across the edge of the grid as next to it.

## The ground (`map_land.h`)

The ground follows the water. A line from the water of each square to the next is the bottom of a valley. It bends where it crosses the edge between the squares.

- On a line, the ground is at the height of the water, with an even slope.
- Between lines there is a floor. Its height is an average of the nearby lines, where closer lines count for more.
- Above the floor, the ground rises with the distance to the nearest line, up to a ridge half way between two lines. Water makes even slopes. Ice makes a wide floor with steep walls. Sediment stays level until far from the line.

The same is then repeated with smaller valleys, each size a quarter as far apart as the last, down to 32 m. These are not in the map. Each size has a grid with one place in every cell. The water of a place flows to its lowest neighbour, with some variation, or straight to a bigger valley if one is near. So small valleys lead into bigger ones.

Valleys that are too small for the requested block size are left out, and the ground gets their average height instead.

Lines are stored in tiles of 32 by 32 cells. Making a tile needs tiles of the next bigger size, so no lock is held while one is made.

Two valleys cannot cross. Inside a square, every part of a valley lies between the square's water and its edge, and no two valleys leave at the same place.

### Which lines are checked

For the valleys of the map, the lines that start or end in the three by three squares around a place are checked. All others are at least 1.2 squares away, and a line has no effect beyond 1.1.

For the smaller sizes, the five by five cells around a place are checked. Any other line starts at least three cells away, ends at least 1.1 cells away, and bends at most a quarter of a cell closer. So it is at least 0.85 of a cell away, which is the limit of its effect.

## Beds of rock (`beds.h`)

The rock has hard and soft beds, in repeating periods. A period is a certain depth of soft rock, with a hard bed on top in two of three cases. Two series exist at once: great beds every 600 m and small beds every 72 m. The seed decides which periods have a hard bed, and how thick it is.

Heights in the beds are measured from the top of the old rock, so rock has negative heights, in 256ths of a metre in the generator's own scale. The map's `bed_scale` converts them to real metres.

The *smooth* ground is where the ground would be if all rock were the same. It says how far erosion has got:

- A hard bed is complete until the smooth ground is down to its top, and is then removed completely. That makes a wall, with a nearly level shelf above it.
- The soft rock just under a hard bed is removed slightly earlier, which leaves a hollow under the edge of the bed. The floor of the hollow is the ground at the foot of the wall.

A *terrace* is the ground between two walls, and a `BedEdge` is where one terrace changes to the next. The great beds are computed first, and the small beds from the result. So a great wall stays in place when the small beds are left out far away.

Whether a bed is still there depends on the ground without its smallest valleys (`Ground::broad`). Otherwise every small bump through the height of an edge would leave a needle of rock as tall as the bed. This ground is also the same for every block size, so walls follow the same lines in all of them.

Beds are fully visible in bare rock: where there is little rain, where ice scraped the ground, or where ridges are high. They are weaker under soil, and disappear under sediment and near the sea.

## Cutting squares along walls (`cut.h`)

A wall follows a line on the ground, not the grid. A square that it crosses is cut:

1. The square is divided into four triangles around its middle.
2. Each triangle is divided along the walls that cross it.
3. Each part gets the ground of its own terrace, which continues over the whole square.
4. An upright wall connects two parts. A hollow may go in under the upper one.

The place where a line crosses a side depends only on the two corners of that side. So neighbouring squares match, and a wall has no gaps.

One bed in three has a hollow along its whole edge, 4 cells deep for a small bed and 10 for a great one. The others are vertical. Where a valley's line goes under an edge, its water makes an *alcove*, which is deeper for bigger valleys. The smallest valleys make none, because their alcoves ran into each other. No hollow is deeper than twice its height, or lower than a metre.

If a wall belongs to a kind of bed that can have a hollow, its sides are always split at the height of the hollow's roof, even without a hollow. So they match the wall next to them: at the start of a hollow, that is the back of the hollow below the roof, and the wall above it.

`SquareWalls` finds the place in a bigger square for each corner of a square of half the size, so that fine ground can change into coarse ground. A corner on a wall moves to the same wall. Any other corner stays if its terrace is the same, and otherwise moves to the nearest place on that terrace.

## Ground for standing and drawing (`land.h`)

A land is made from a map, or it is the trial land: invented hills with two mounds, a cave in each, two arches and a few loose objects.

- The ground of the trial land is columns of layers, which become pieces.
- The ground of a map is triangles, the same ones that are drawn nearby. It is a surface with nothing under it.

Ground is drawn in several block sizes. Each is twice as big as the last, and reaches twice as far. It is made in tiles of 16 blocks and moves by two tiles at a time, the smallest step that keeps both its outer edge and the hole in its middle on the edges of tiles. The first size reaches at least four steps: it can be off centre by one step, and must still end before the next size starts to change into its far form.
