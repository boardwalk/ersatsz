# Terrain generation

How the map of the world is made, and why. It started as design notes, revised on 2026-12-12 to match the engine. The items under "Decisions so far" came from Dan. The rest of the design is a proposal, to be tuned by feel. "What is built" describes the current state.

The game uses this land with `--map-land`. Without it, the land is flat for now.

Related documents: [land.md](land.md) (how the ground is computed from the map), [land-drawing.md](land-drawing.md) (how it is drawn) and [world-scale-and-travel.md](world-scale-and-travel.md) (how the player crosses and uses the world).

## Decisions so far

- The world is one planet of roughly Earth's size. In the engine it is a flat square, 2^17 sectors (33,554 km) on a side.
- It is seen from the ground and from high up. There is no view from orbit.
- The map is a flat square grid that wraps east-west and north-south, like the engine's world. This replaced an earlier decision for an equirectangular map. Better projections, such as a cube-sphere, are not worth the complexity.
- The far north and far south are cold, and it is temperate to hot in between, as on Earth. A character who keeps walking north arrives in the far south, which is the same cold band, and then it gets warmer again.
- The look is stylized, like Breath of the Wild, and not photoreal. The *shape* of land and water should be realistic. The style of rendering is a separate question.
- The shipped map only contains what cannot be generated locally when needed. Everything cheap and local is generated at runtime.
- After generation, large-scale terrain is not edited. Content goes where the land already suits it, or the land is patched locally, for example to fit a bridge.
- Source data and the global simulation are not shipped, only their results.
- Most of the work will be tuning until it feels right.
- At first, water is only a colour that shows what it is. The rest comes later.
- At first, the map is viewed as pictures from the generator, not in the game.

## The main principle: only store what is not local

For every piece of data, ask: can this be computed from a small area, quickly, and without iteration? If so, generate it at runtime. If not, it belongs in the map.

Most of what is not local in terrain is water.

| Scale | What | Why it is not local |
|---|---|---|
| Global | Continents, mountain ranges, sea level (tectonics, uplift) | They decide the layout of everything. They are smooth, so a coarse grid is enough. |
| Catchment | Rivers, lakes, closed basins | The size of a river depends on everything upstream. Its height depends on the whole path to the sea. |
| Region | Climate: rain and temperature | A rain shadow depends on land hundreds of km upwind. Climate is smooth, so a coarse grid is enough. |
| Local | Hillsides, small streams, surface detail | Only nearby processes shape the ground between channels. It can be reconstructed locally from the channels. |

## What the shipped map should contain

1. **Uplift or base height,** at about 10 to 50 km. This defines continents and mountain ranges.
2. **The river network as a graph.** Its nodes have a position, a height and an amount of water. Only streams above a certain drainage area are stored. Smaller ones are generated when needed, and only have to flow down into a stored stream.
3. **Lakes and sea level.**
4. **Climate:** coarse grids of rain and temperature.
5. **Rock types:** a coarse grid with a few types.
6. **Patches:** local changes for handmade places.

This was estimated at tens of megabytes. A full height map at about 1 km has 32,768 x 32,768 samples, about 2.1 GB at 16 bits. That would be possible too, so the main advantage of this design is not its size but correct rivers at ground level, and a world that can be searched.

## The offline generator

It is not shipped. The plan:

1. **Uplift map.** A coarse picture of how fast the land rises at each place: fast along mountain ranges, slowly in plains, and sinking where the sea should be. It is a speed, not a height. The heights come from step 2, as a balance between uplift and rivers that cut down. So the uplift map decides where the ranges are, and erosion decides their shape. A second picture says where land and sea are at the start: the land starts low and nearly flat, and the sea floor stays as it is. Both can be painted by hand, or made from a simple sketch of a few plates that each drift in one direction, with the most uplift where two collide. A full simulation of plate tectonics is not needed.
2. **Coarse river erosion.** The stream-power model, on a grid of about 2 to 5 km:
   `dz/dt = U - K * A^m * S^n`
   where `U` is uplift, `A` is the drainage area upstream, `S` is the slope, and `K` is how easily the rock erodes. This makes ranges with consistent drainage. With an implicit solver, a step takes nearly linear time.
3. **Climate.** Simple rules for latitude, height, and rain shadows from the usual winds. Rain changes the amount of water, so steps 2 and 3 can alternate a few times.
4. **Water routing.** Fill hollows or turn them into lakes, compute how much water flows where, and extract the rivers above the threshold.
5. **Derived maps.** Slope, flow and deposits come from the steps above, and help with biomes and place search.
6. **Export** the data listed above.

## Reconstruction at runtime

The game generates the ground in chunks as the player approaches, always the same from the seed and the map.

- **Prefer formulas over iteration.** In balance, the stream-power model gives the slope directly: `S = (U/K)^(1/n) * A^(-m/n)`. The height can be built outwards from the rivers, from the distance to the nearest stream, the local uplift and the rock type.
- **Small streams** are generated inside the area between stored streams and ridges. A catchment is the natural local unit.
- **Rivers are carved from the graph,** not from enlarged heights. So they always flow downhill and have a sensible width.
- **Avoid local iterative erosion** unless a region really needs it. It leaves seams between chunks, unless they overlap a lot.
- **From high up,** the coarse data is used directly, with detail added by distance.
- **Only integers.** Collision must be the same on every machine, so everything that the game computes from the map uses integers. The offline generator can use floats. Anything that needs powers or roots, such as the slope formula, is computed offline and stored.
- **The same land in every block size.** Ground is drawn in blocks that double in size with distance. A river that is narrower than a block does not appear in it, but its valley does, and near and far ground must meet.

## The shape of the map

- The world is flat and wraps in both directions, so every square of the map has the same size, and there are no poles. The generator does not need to correct for latitude, and its grid wraps at both edges.
- Squares are a power of two of sectors across, so that they line up with the sectors. 8 sectors (2 km) give 16,384 squares each way, and 32 sectors (8 km) give 4,096.
- Climate depends on how far north or south a place is: warmest in the middle, and coldest at the edge where north and south meet. That is 16,777 km, compared to 10,000 km on Earth.
- The world has about 2.2 times Earth's area.

## Style

The global data stays physically plausible. The art direction is in the local reconstruction, which does not have to be realistic.

- Exaggerate heights. Real slopes are gentle, and look flat in a game.
- Make cliffs steeper and peaks sharper, for strong silhouettes.
- Give slopes clear classes for gameplay: walkable, climbable and impassable.
- Use rock types for style. Layered rock is cheap, and gives mesas, terraces and cliffs.

## Avoiding sameness

If the same rules apply everywhere, everything looks the same: each mountain is mathematically unique, but they all feel identical (Kate Compton's "10,000 bowls of oatmeal").

- Vary the inputs by region: rock type, uplift, climate, and the settings of the local reconstruction. Regions should differ in kind, not only in seed.
- Give each region at least one feature that breaks its own rules.
- Emphasize natural landmarks instead of adding uniform ones.

## Searching for places, and patches

Large-scale terrain does not change after generation, so placing content is a search in the map.

- **Landmarks:** look for prominence and isolation.
- **Views:** compute what is visible from likely routes. This can find landforms that hide a landmark and then reveal it as the player goes around or over them.
- **Rivers:** for example, a river of a certain size in a valley of a certain depth, or a pass between two basins.
- **Variety:** give each landmark a type, and keep landmarks of the same type apart, so that nothing repeats within a region.
- **Patches:** local changes to heights and features, blended into the generated terrain. They must not break the drainage: a patch at a stored stream has to keep that stream's heights.

## What to leave out

- A real simulation of plate tectonics.
- Sediment transport and calibrated erosion rates.
- A model of the atmosphere.
- Fine erosion with water droplets. It is the wrong model at the scale of kilometres, and stylized rendering would hide its detail.

## The alternative: real planets

- Earth's heights, including the sea floor, are available at about 450 m (ETOPO, GEBCO). There is good data for Mars and the Moon, but it is mostly craters. Only Earth has terrain shaped by rivers.
- People recognize Earth by its coasts. It could be disguised by changing the sea level, swapping land and sea, or cutting it up and rearranging it. Rearranging breaks the drainage, which would have to be computed again.
- So Earth is more useful as a reference for statistics and detail than as a layout.

## Steps

1. **Generator and pictures:** done. A tool goes from a seed to an uplift map, runs erosion with water routing, lakes and sea level, and writes pictures. Later it became much more like real land: see "Compared with Earth".
2. **Map file and checks:** done. Heights, rivers, lakes and sea level, in named sections so that more can be added.
3. **The coarse land in the game:** done.
4. **Rivers at ground level:** the valleys are done, but there is no water in them.
5. **Later:** small valleys made at runtime (done), style, patches, place search.

## What is built

`ersatsz-mapgen` (`tools/mapgen`) makes a world from a seed. It writes the map (`world.map`) and pictures of the plates, the relief with its rivers, and the drainage into a folder, `build/map` by default. `--closer E,S,W` adds a picture of an area W km across, with its middle E km east and S km south of the middle of the world. `--look FILE` with `--closer` draws the game's ground from straight above, without running the game, which is a quick way to see the effect of a change. An unknown option prints the list of settings.

It works in this order:

- **Plates.** The crust is divided into plates (40 by default) of very different sizes. Each is a continent or ocean floor, and drifts in its own direction. The large ones are mostly ocean floor, so that the land is in several pieces.
  - Between two colliding continents there is a mountain range, with high ground behind it on the upper one and a sinking trough on the other.
  - Where ocean floor goes under a continent, there is a range along the coast. Between two ocean floors, there is a broken line of islands.
  - Where two continents move apart, a long narrow valley sinks.
  - Away from the edges, most of a continent hardly moves. Some large areas rise slowly, some sink, and some are lifted late and as a whole.
  - The rock is softer in some areas than in others.
- **Rain.** Winds blow along the latitudes: from the east near the warm middle, from the west half way out, and from the east again beyond that. Air gets wet over the sea and loses its rain over land, faster where it rises over high ground. So a range has a wet side and a dry side, and the middle of a large continent is dry.
- **Erosion.** 150 steps of 200,000 years. In each step, water is routed over the land, the land rises or sinks, and each river cuts down, faster with more water and softer rock. It carries the material away and drops it where it slows down. A hollow fills with water until it overflows at its lowest edge, keeps what its rivers bring, and becomes a plain when it is full. The late lift happens in the last 30 steps. The rivers have no time to cut that ground up, so it stays high and nearly level, with steep edges full of valleys.
- **Heights.** At the end, heights are scaled so that 1% of the land is above 4,000 m. The single highest place would be a bad reference, because it can be extreme. Heights are not compressed: a peak rises above its neighbours as far as erosion left it.
- **Ice on mountains.** Rivers alone do not limit mountains: one peak in a dry area reached 20 km. Ice wears down the ground above the snow line, faster with height and snowfall. So the highest peaks are where the land rises fast, the snow line is high and there is little snow. The snow line is at about 4,600 m in the warm middle of the world, and lower towards the cold edges. An earlier version compressed heights above 4,000 m under a limit, which flattened the very mountains that should be the sights of the world.
- **The ice age and the sea.** This comes last, too late for rivers to repair. Ice covered the cold areas in the far north and south, and high mountains everywhere. It dug along the valleys, even where water had no outlet, and scraped wide hollows between them. The ground under the thickest ice is still lower. Then the sea rose by a few tens of metres. Where there was no ice, the narrow inlets of the sea are assumed to have filled with silt. The result is lakes, long inlets on cold coasts, and coasts where the sea has flooded hills and valleys.
- **The map file.** [land.md](land.md) lists the grids. The file also has the river nodes (place, height, amount of water, next node, lake) and the lakes. With squares of 8 km it is 172 MB. `land::find_map_faults` lists the problems of a map, such as water that flows in a circle or crosses other water, and rivers that flow uphill, lose water, are not where their square's water is, or cross without joining. The generator reads its own file back and checks it, and `build.py check` makes a small map.
- **A height is the floor of a valley.** Each square has one height, which is that of the stream through it, at a place that the game and the generator both compute from the seed (`land::get_water_place`). The land between streams is higher, by the square's relief. That is three times the typical difference in height to the squares around it, using the middle value of the eight (`--relief`). So a square in a wide level valley has no relief, and one on a slope or between peaks has a lot. With a factor of three, about a quarter of the land has ridges of 300 m or more, similar to the hills and mountains on Earth.
- **Rock.** The generator keeps three heights for each square: the ground, the surface of the rock (lower than the ground if there is sediment on it), and the top of the old rock, where the surface would be without any erosion, and which rises with the land. The ground minus the rock is the sediment. The top minus the ground is the erosion, and so the depth in the rock.
  - The rock has beds, measured down from the top (`src/land/beds.h`, shared with the game). Great beds are hard beds of 80 to 180 m, in two of three periods of 600 m. Small beds are 8 to 23 m, in periods of 72 m. These are in the generator's own metres, before the land gets its final height. In the current world, one of them is 0.52 m.
  - The beds end at a certain depth, from zero to several kilometres depending on the area. Below that, the rock is all the same.
- **Rivers and rock.** A river cuts loose sediment at twice the normal speed, soft beds a quarter faster, hard great beds at 0.4 of the speed, and the rock under the beds at 0.7. So erosion slows down at hard beds. In the current world they are the surface of 31% of the land, much more than their share of the rock, and the ground on them is about half as rugged as on soft beds. That makes tablelands. The small beds are too thin for squares of 8 km, so only the game uses them.
- **What shaped the ground.** Sediment: the sea, the floors of lakes, and land with at least 10 m of sediment (`--laid`). Ice: where the ice of the ice age was, unless that much sediment covers it now. Water: everything else. In the current world these are 3%, 29% and 68% of the land. `shaped.png` shows this with the relief, and `rocks.png` shows the surface: sediment, a hard bed, a soft bed, or the rock under the beds.
- **Soil.** The generator has no soil. The game uses rain instead: below 0.3 m a year the rock is bare, and above 0.8 m it is covered. This is a placeholder for soil that forms where rock weathers and moves downhill, and the style will need something better.
- **Sea.** Water at or below sea level is only sea if it is connected to the open sea. Other ground below sea level is a hollow like any other, and holds a lake. In the map, the floor of such a lake is just above sea level, so the lake is shallower than it should be.
- **Time.** About 8 seconds with squares of 33 km, 37 seconds with 16 km, and three minutes with 8 km. It has not been run with 2 km. Measuring a map with squares of 8 km takes about as long again.

### In the game

[land.md](land.md) explains the rules for the ground: valleys and ridges, beds, terraces, walls, hollows and alcoves. [land-drawing.md](land-drawing.md) explains block sizes, tiles and the far form. This section has the reasons, the measurements, and the attempts that failed.

- **Hollows under walls.** The floor of a hollow is the ground at the foot of the wall, continued under the bed. In the first version, the hollow was dug down from the bottom of the bed while the ground outside stayed level with it, which left a trench along the foot of a third of the walls. One rule gives cliffs, ledges, flat-topped hills, stepped canyons, walls across streams and overhangs. They follow spurs and gullies, because water made the ground that they are cut from. The beds tilt with the top of the old rock, which is almost level in most of the world.
- **Two series of beds.** Great beds use the smooth ground, and small beds use the result. In the first version it was the other way round, and a great wall moved by some metres where the small beds were left out.
- **Different overhangs.** One bed in three has a hollow along its whole edge, 2 m deep for a small bed and 5 m for a great one. The others are vertical. Valleys add alcoves: 10 m deep and 48 m wide to each side at the map's rivers, down to 3 m deep and 10 m to each side at valleys that are 128 m apart. Each bed scales this by its own factor, from 0.5 to 1.5, which depends on the seed and is the same everywhere. In six test areas, between a fifth and three quarters of the length of the walls was vertical. In the first version every bare wall had the same hollow along its whole length. Then the smallest valleys, 32 m apart, had alcoves too, and those merged until four fifths of a wall was alcove.
- **Where beds are visible.** Fully in bare rock, at a quarter of the strength under soil, where walls become steps in a slope, and not under sediment, below the beds, or within 40 m of the sea. Whether a bed exists at a place depends on the ground without its smallest valleys. With every bump included, there were needles of rock 70 m high and 1 m wide.
- **Cost.** About a microsecond for a height nearby, and a third of that far away. A chunk of ground to stand on takes about a third of a millisecond. The very first takes about 10 ms, while the valleys around it are computed. The world starts about a second slower than with the trial land.
- **The sea** is flat, and can be walked on for now.
- **Colour** depends on height: grass, bare rock above 3,000 m, and snow above 4,500 m. Ground with a slope of more than 0.9 is bare rock at any height.
- **Block sizes.** 11 sizes: 2 m blocks up to 384 m, 4 m blocks up to 768 m, and so on up to 393 km. That is about 6 million triangles. In the first version the 2 m blocks ended at 96 m, so everything beyond was four times coarser than now.
- **The far form.** A ring starts to change into the next size at five eighths of its reach, and is finished one step before its edge, so nothing jumps. For the first size that is between 240 and 320 m, and it doubles for each further size.
- **Walls are cut into the ground** (`src/land/cut.h`, `src/view/map_mesh.cpp`). Before, a wall was a row of squares that were stretched from the top of the wall to its foot. It followed the grid in zigzags, and was at a different place in each block size.
- **The same lines in every size.** The lines of the great walls are computed in the same way for all blocks from 2 m to 512 m. Only their precision changes. The larger sizes therefore compute more valleys than their heights need, which adds about half a second to the start.
- **Walls in the far form.** As a ring changes into the next size, its walls slide sideways onto the lines of that size, by a few centimetres nearby. A wall that the next size does not have, such as a small bed beyond 8 m blocks, becomes flat.
- **Collision matches the picture.** The physics engine gets the same triangles that are drawn for the nearest blocks (`land::make_ground_faces`), one mesh for each chunk. So a character can walk to the edge of a wall, fall down its side and walk in under an overhang. The ground is a surface with nothing under it, so `land::is_in_ground` uses the cut squares to check whether a place is underground, and characters that are put there move up to the surface. The trial land still uses blocks for collision.
- **Checks.** `ersatsz-landcheck` checks that the land is one surface without gaps: inside each tile, between tiles, and between block sizes. It also checks that collision and drawing use the same triangles, and that a character comes to rest on the ground at the start.
- **Tiles.** When the rings move, only the new tiles are made, on all threads. A tile is the same wherever the rings are, so no part of the ground moves on the screen, as measured before and after a step. A vertex takes 40 bytes, and the land takes about 300 MB on the graphics card.
- **The start** is a place in the current world that was chosen by hand, in a dry area of flat-topped hills and canyons. `--start E,S` starts somewhere else.

Known limits:

- **The map's valleys only have eight directions,** because the generator sends the water of each square to one of its eight neighbours. Over long distances, valleys run north, east or diagonally, and several can meet like the spokes of a wheel. Bending them at the edges of squares hides the straight lines but not the directions. A finer grid, or water that can flow in any direction, would solve this.
- **Hillsides are flat.** The ground rises evenly from straight lines, so close up a hillside has flat faces that meet at sharp edges. Where one of the map's valleys cuts through beds, it is a straight slot.
- **Missing features:** arches, caves deeper than a few metres, boulders, and loose rock below walls.
- **Less detail far away.** Small beds disappear in blocks above 8 m, and all beds in blocks above 512 m. Bare rock depends on the slope in the current block size, so there is less of it far away. These changes are gradual. Hollows are only drawn in the smallest blocks and close between about 60 and 90 m, so cave mouths are not visible from far away.
- **The ground is not visible from inside.** The camera stays out of it (see [camera.md](camera.md)), but a camera placed by hand can be in it.
- **The ground is higher than the map.** The map has the heights of valley floors, so the land is about 90 m higher on average than the numbers that are compared with Earth. Peaks are some hundreds of metres above the highest squares.
- **A faint line** can appear where the block size changes, because the smaller valleys end there.
- **Cracks when flying fast.** Thin gaps between block sizes can appear until the tiles catch up.
- **Walls still slide a little far away.** Beyond 32 m blocks, the lines of walls have bends that the blocks cannot follow. A wall typically moves by one or two pixels as its ring changes, and by ten at worst.
- **No water** in the valleys. Lakes are dry hollows, because the map does not say which squares belong to which lake.
- **Colour ignores shape.** A cliff at low height is grass.

### The current world

`assets/world.map` is seed 1 with squares of 8 km and the default settings. It has the same continents as an earlier version of seed 1, but other rivers, because rivers now depend on the rock. Nothing about it is final, and it is made again when the generator changes. It is in Git LFS, and the game downloads it. The build server does not download files from Git LFS, so the checks make small maps of their own.

To make it again:

    uv run build.py --config release build
    build/linux-x86_64-release/bin/ersatsz-mapgen --seed 1 --across 4096 --out build/world-seed1
    cp build/world-seed1/world.map assets/world.map

Then run `uv run build.py publish`, so that the game can download the new file.

The generator uses floats and several threads, so another machine or version may not make exactly the same file. The stored file is the world, not the seed.

### Choosing a world

`uv run tools/seed_sheet.py` makes a page, `build/seeds/seeds.html`, with a small picture and a few numbers for seeds 1 to 30 (or `--seeds 40-99`), on a coarse grid to be quick. The page can be sorted by any of the numbers. The full pictures and the maps are next to it, in a folder for each seed.

### Compared with Earth

`uv run tools/measure_map.py build/map/world.map` measures a map and prints each number next to Earth's. Earth's numbers were measured in the same way, on squares of the same size, from NOAA's ETOPO2 heights. The top of that script says where to get the data and what its limits are. The numbers show what the generator is missing. They are not a goal.

The first worlds looked like noise, with the same texture everywhere. The numbers showed why: a tenth of neighbouring squares were nearly level, compared to a third on Earth. There was half of Earth's share of land above 1,000 m, and a sixth of its islands. The roughness was almost the same everywhere. Each later addition was for something that the numbers showed to be missing:

- continents that are still in the middle, and sediment, for plains
- late lift, for high level ground
- ice and the rising sea, for lakes and coasts
- rain and soft rock, for differences between places
- plates of many sizes, for land in several pieces

Seed 1 with squares of 8 km, before those additions and after:

| | Before | After | Earth |
|---|---|---|---|
| Land above 1,000 m | 8% | 27% | 21% |
| Land above 2,000 m | 1.5% | 6.9% | 6.4% |
| Median height of land | 338 m | 433 m | 386 m |
| Neighbouring squares that are nearly level (under 1 m a km) | 10% | 21% | 34% |
| Relief of the middle 524 km patch | 401 m | 535 m | 614 m |
| Roughness exponent, 10th to 90th percentile of patches | 0.32 to 0.37 | 0.36 to 0.54 | 0.37 to 0.62 |
| Largest land, share of all land | 89% | 34% | 59% |
| Lands of 10,000 to 100,000 sq km, per 100M sq km of land | 5.9 | 20 | 29 |
| Lands of 1,000 to 10,000 sq km, per 100M sq km of land | 18 | 39 | 108 |
| Median distance from land to the sea | 861 km | 675 km | 384 km |
| Coast in the middle coastal patch, in lengths of its side | 1.9 | 2.7 | 2.9 |
| Land in a hollow deeper than 10 m | 0% | 0.9% | up to 9% |
| Lakes on the map | 1 | 1,507 | |

With squares of 16 km, 36% of neighbouring squares are nearly level, compared to 39% on Earth. So the result still depends on the grid, more than Earth's does.

Known differences from Earth:

- **Hollows.** Several per cent of Earth's land is in basins without an outlet, mostly dry. Here every hollow fills and overflows, as if there were enough rain everywhere. Dry basins need lakes that lose water to the air.
- **Islands.** There are about half as many small ones as on Earth, for the same amount of land.
- **Mountain ranges follow the edges of plates.** Those are curved now, but smooth. Nothing folds or breaks a range yet.
- **Small lakes are missing.** Most real lakes are smaller than a square. The map should say where areas with lakes are, and the game should make the lakes.
- **Seeds differ a lot** in how much land is high, and how much of it is in one piece.

What we learned:

- **The map knows nothing smaller than its grid.** Everything finer than a few squares must come from the game.
- **Rivers alone leave no lakes.** They fill every hollow or cut through its edge. All lakes here come from the ice, from sinking ground, or from late lift that dams a valley.
- **If the sea rises a lot, every coast is a flooded valley.** On level plains, 100 m floods far inland along every stream. So the sea rises by a few tens of metres, and rivers are assumed to have filled their valleys, except on cold coasts.
- **Streams in dry areas must not drop their sediment much more easily than in wet areas.** When they did, dry land was rough from square to square.

## Open questions

- Should the uplift map come from plates made from the seed, as now, or be painted?
- Which grid size and which threshold for stored rivers? The threshold is a setting, 5,000 square km for now.
- How should dry basins work, with lakes that lose water to the air and do not overflow?
- How should the map say where there are lakes smaller than its grid?
- How much should heights be exaggerated, and should that vary by region?
- Should some regions get a finer offline pass (10 to 30 m), instead of only reconstruction at runtime?
- What format do patches have, and how are they blended?
- How is the ocean floor handled, if it is ever visible or reachable?

## References

- Cordonnier et al., 2016. "Large Scale Terrain Generation from Tectonic Uplift and Fluvial Erosion."
- Génevaux et al., 2013. "Terrain Generation Using Procedural Models Based on Hydrology."
- Kate Compton, "So you want to build a generator" (the oatmeal problem).
- ETOPO and GEBCO global relief datasets.
