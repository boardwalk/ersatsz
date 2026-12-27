# Drawing the land

The surface of the land is drawn as meshes that `src/view` makes from the ground (`docs/terrain-generation.md`). There are two kinds of land: the simple one that is computed, and the one from a map. Both work the same way here.

## Tiles

- The land around the camera is drawn in several block sizes, each twice as big as the one before. The smallest blocks are nearest. Each size covers a square with a hole where the smaller size is.
- Each size is split into tiles, and each tile has its own mesh.
- When the camera moves far enough, the squares move with it. Only the new tiles are made, on other threads, and all of them appear at the same time.
- Several views of the same land, such as split screen, share their tiles through a pool.
- If a place cuts a hole in the land, the tiles it touches are made again at once. Tiles that were being made at that moment are corrected when they arrive.

## The far form

To avoid a visible jump between block sizes, each mesh stores a second shape: the same ground in blocks twice the size. This is its far form. With distance, the shader moves each vertex from one shape to the other. Where a size ends, it has completely become the next one.

- A top is drawn as four triangles around the middle, because the far form may be split along the other diagonal.
- Normals are computed from heights and not from triangles, so neighbouring meshes match.
- Sides of blocks are computed from only the two corners of that side, for the same reason. Otherwise there would be gaps.
- Only the smallest blocks show hollows. They would open and close with distance otherwise.

## Walls in land from a map

The rock of a map has beds, which end in walls (see `src/land/cut.h`). A square that no wall crosses is one slope. A square that a wall crosses is cut into parts, one for each terrace, with the wall standing between them.

In the far form, the walls of bigger blocks run in slightly different places, so vertices on a wall can also move sideways. A wall that does not exist in bigger blocks becomes flat there, and a wall that only exists there is flat nearby.
