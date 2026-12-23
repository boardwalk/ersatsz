# The land

How `src/land` makes ground. The map is made offline by `ersatsz-mapgen`: see [terrain-generation.md](terrain-generation.md). How the ground is drawn is in [land-drawing.md](land-drawing.md).

Everything here is whole numbers, so the ground is the same on every machine and in whatever order it is asked for. Heights are in steps above the sea, distances in cells, and shares in parts of 65,536 unless a comment says otherwise.

## The map (`map.h`)

A map holds what cannot be worked out from nearby. For each square of a grid that wraps round the world:

- `heights`: how high its water runs, in metres. Zero or less is sea.
- `down`: which of the eight squares round it the water goes to next. From the bottom of a hollow that is uphill, towards the way out.
- `relief`: how high the ridges stand above the water, in tens of metres.
- `shaped`: whether water, ice or sediment gave the ground its shape.
- `raised`: how high the top of the old rock would be if nothing had been worn away, in metres. The beds are measured down from it.
- `cover`: how far down from there the rock is in beds, in fifties of metres.
- `sediment`: how deep sediment lies on the rock, in metres, 255 for that or more.
- `rain`: in fiftieths of a metre a year.

Besides the grids it has the rivers, as nodes that each lead to the next, and the lakes. The file is a list of named sections; one that is not known is skipped.

The water of a square is up to 0.2 of a square off its middle, so rivers do not follow the grid. It has to stay under a quarter: two streams that share no square pass at least 0.7 of a square apart when drawn between middles, so with places this near the middles they cannot touch.

`find_map_faults` says what is wrong with a map. In a sound one all water reaches the sea without a ring or a crossing, rivers run downhill and gather water, and the heights are as smooth across the grid's edge as next to it.

## The ground (`map_land.h`)

The ground follows the water. A line from each square's water to the next is the bottom of a valley, bent where it crosses the edge between them.

- On a line the ground is as high as the water, falling evenly.
- Between lines there is a floor: the heights of the lines near by, each counting for more the nearer it is.
- Above the floor the ground rises with the distance to the nearest line, up to a ridge half way between two. Water cuts even sides, ice leaves a wide floor with steep walls, and sediment stays level until well away from the line.

Then the same again, smaller. Each size has valleys a quarter as far apart as the last, down to 32 m. They are not in the map: each size has a lattice with a place in every cell, and the water of a place runs to the neighbour that is most steeply downhill, give or take, or straight to a bigger valley if one is near. So small valleys run down into bigger ones.

A valley that is too small for the block size asked for is left out, and the ground put at its average height.

Lines are kept in tiles of 32 by 32 cells. Making a tile asks for tiles of the size above, so no lock is held meanwhile.

Two valleys cannot cross: everything of a valley inside a square runs between that square's water and its edge, and no two leave by the same place.

### Which lines are looked at

For a valley of the map, lines that start or end in the three by three squares round a place are weighed. Any other lies wholly further out and comes no nearer than 1.2 squares, and a line counts for nothing beyond 1.1.

For the smaller sizes the five by five cells round a place are looked at. A line left out starts three cells off or more, what it runs to is at least 1.1 cells off, and it bends no more than a quarter of a cell nearer. So nothing left out is nearer than 0.85 of a cell, which is the furthest that counts.

## Beds of rock (`beds.h`)

The rock lies in beds, some hard and some soft. They come in periods: so many metres of soft rock with, two times in three, a hard bed on top. There are two stacks at once: great beds every 600 m and small ones every 72 m. The seed says which periods have a hard bed and how thick it is.

Bed heights are measured from the top of the old rock, so rock is at negative heights, in 256ths of a metre of the generator's own scale. The map's `bed_scale` turns them into true metres.

The *smooth* ground is where the ground would be if the rock were all one kind. It says how far the wearing has got:

- A hard bed stands until the smooth ground is down to its top, and then all of it goes at once. That makes a wall, with a nearly level shelf above it.
- The soft rock just under a hard bed goes a little earlier, which leaves a hollow under the bed's edge. The hollow's floor is the ground at the foot of the wall.

A *terrace* is the ground between one wall and the next, and a `BedEdge` is where one gives way to the next. The great beds are worked out first and the small ones in what they leave, so a great wall does not move when the small beds are left out far away.

Whether a bed still stands goes by the ground without its smallest valleys (`Ground::broad`). With every valley in it, each small bump through the edge's height would leave a needle of rock as tall as the bed is thick. It is also the same ground for every block size, so walls run along the same lines in all of them.

The beds show in full in bare rock: where little rain falls, where ice scraped the ground, or where ridges are high. They show less under soil, and not at all under sediment or by the sea.

## Cutting squares along walls (`cut.h`)

A wall is a line on the ground, not on the grid. A square it crosses is cut:

1. The square is divided into four triangles round its middle.
2. Each triangle is divided along the lines of the walls that cross it.
3. Each part gets the ground of its own terrace, carried on over the whole square.
4. An upright wall stands between two parts, and a hollow reaches in under the upper one.

Where a line crosses a side depends only on the two corners of that side, so squares next to each other agree and a wall has no gaps.

One bed in three is undercut all along, 4 cells deep for a small bed and 10 for a great one; the others are sheer. Wherever a valley's line runs under an edge its water makes an *alcove*, deeper for a bigger valley. The smallest valleys make none, since theirs ran into each other. No hollow is deeper than twice its height, or lower than a metre.

A wall whose kind of bed can have a hollow is split at each end at the height of the hollow's roof, whether or not there is a hollow there. So its sides match whatever it meets: where a hollow begins, that is the back of the hollow below the roof and the wall above it.

`SquareWalls` says where a corner of a square of half the size belongs in a bigger one, so that fine ground can turn into coarse ground. A corner on a wall goes to the same wall. Any other stays where it is if the terrace is the same, and otherwise goes to the nearest place that is on it.

## Ground to stand on and to draw (`land.h`)

A land is either made from a map or is the trial land: invented hills with two mounds, a cave into each, two arches, and a few loose objects.

- The trial land's ground is columns of layers, which become pieces.
- A map's ground is triangles, the same ones that are drawn near by. It is a surface with nothing under it.

Ground is drawn in several block sizes, each twice the last and reaching twice as far. Each size is made in tiles of 16 blocks and moves two tiles at a time, the least that keeps both its outside and the hole in its middle on tile lines. The first size reaches at least four such steps: an area can lie a step off centre, and still has to stop short of where the next size starts to change into its far form.
