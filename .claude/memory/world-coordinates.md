---
name: world-coordinates
description: World position scheme agreed and built 2026-12-11 — 256 m sectors packed 21 bits per axis into a 64-bit id, float offset within the sector, home sector at the midpoint; half-metre placement grid of pieces, not blocks
metadata:
  type: project
---

Discussed 2026-12-11, before any code. The user's reference is an older game whose map was 256x256 blocks of 192 m, positions being a block id plus a float offset, with a one-byte height that could not go below sea level. They want the same shape, much larger, with real height range.

**Agreed by the user in outline** ("not too far off from my inspiration", "a totally reasonable expansion"):
- A position is a sector (x, y, z) plus a float offset (x, y, z) from that sector's origin.
- The sector packs into a 64-bit id, 21 bits per axis.
- The world grows from the centre: the home sector is the midpoint value (2^20) on each axis. This was the user's call. My reading: in code that is signed sector coordinates with home at zero, biased by 2^20 when packed.
- A latitude/longitude readout could come later (user's remark, not a task).

**Then agreed ("All right, agreed. Let's get going"):** sectors are 256 m cubes; partitions own sets of sectors on a static address grid, starting as whole vertical columns; sea level at world y = 0, the bottom of the home sector; signed sector coordinates in code with home at zero.

**Built 2026-12-11 in `src/world/position.h`:** `Sector`, `Cell`, `Position` (sector + float offset), `normalize`, `make_position`, `get_cell`, `get_offset`, `add_offset`. Conventions I chose while building, not discussed: x east, y up, z south (right-handed); cell (x,y,z) fills from its own corner to the next cell's. `checks/world` tests the arithmetic. The first dungeon sits 996 m east and 412 m north of home, across the line between sectors 3 and 4 in x and across sea level.

**The grid (reworked the same day at the user's direction, see [[design-direction]]):** the first version was a 1 m voxel grid (`Block`, `Blocks`); the user rejected that. Now the grid is 0.5 m cells (`kCellsPerMetre = 2`, one constant) and the world is a list of `world::Piece` (`src/world/pieces.h`): a shape (`Box` or `Ramp` so far), a surface, and the box of whole cells it occupies. Collision and drawing are both derived from the piece's shape, not from the grid. Pieces are grouped into 16 m chunks by their lowest corner. Since the same day the level also lists its spaces (`world::Space`, boxes of air), and the first dungeon is rock carved around them under a grass field: see [[seeing-into-spaces]]. Half a metre is my proposal in answer to the user's doubt about 1 m, with 1 m kept as the usual module and the size of the floor's checkerboard squares; not yet confirmed by the user.

**Why:** sim arithmetic stays in small local floats, so content behaves identically wherever it is placed, and the partition address is part of every position. See [[sim-architecture]] and [[engine-direction]].

**How to apply:** simulation arithmetic stays in floats measured from a partition's origin; anything that crosses partitions or is stored uses `Position` or `Cell`. Place test content away from the home sector so offsets and sector crossings are exercised. Range is +/-268,435 km per axis, so the format is never the limit.

Decided 2026-12-12: the world wraps at 2^17 sectors each way horizontally (33,554 km round, a torus; no wrap vertically). Not built when written: distances must be taken the short way round. See [[landscape-and-far-view]].

2026-12-29: the packed 64-bit `SectorId` was removed, since nothing used it. The range that is allowed is still 21 bits an axis (`world::is_valid`).
