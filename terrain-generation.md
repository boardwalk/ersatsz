# Terrain Generation

Status: design notes from an early discussion, revised on 2026-12-12 to match the engine. The first two of the "First steps" below are built: see "What is built". Nothing is in the game yet. Items under "Decisions so far" came from Dan; everything else is a proposal to be tuned by feel.

Companion document: `world-scale-and-travel.md` (how the player crosses and uses this world).

## Decisions so far

- The world is a single planet at roughly Earth scale. In the engine it is a flat square, 2^17 sectors (33,554 km) on a side.
- It is seen from ground level and from high altitude. It is not an orbital-view game.
- The map is a flat square grid that wraps east-west and north-south, as the engine's world does. This replaces the earlier decision to store it equirectangular. Fancier projections (cube-sphere etc.) are not worth the complexity.
- The far north and the far south are cold, and in between is temperate to hot, as on Earth. A character who keeps walking north comes round into the far south, which is the same cold band, and then gets warmer again.
- The look is stylized (Breath of the Wild territory), not photoreal. Realism matters for the *shape* of land and water; rendering style is a separate concern.
- The shipped map should contain only what cannot be generated locally on demand. Anything cheap and local is generated at runtime.
- After the initial generation, large-scale terrain is not edited. Content is placed by finding sites that already work, or by patching terrain locally (e.g. to fit a bridge).
- Source data and the global simulation do not ship. Only their outputs do.
- Expect most of the work to be tuning until it feels right.
- At first, water is only a colour: enough to show what is being looked at. It is filled in later.
- At first, the map is looked at as pictures written by the generator, not in the game.

## Core principle: store only what is non-local

The question for every piece of data is: can this be computed from a small neighbourhood, quickly, without iteration? If yes, generate it at runtime. If no, it belongs in the map.

The non-local part of terrain is mostly water.

| Scale | What | Why it is non-local |
|---|---|---|
| Global | Continents, mountain ranges, sea level (tectonics / uplift) | Sets the layout of everything. Smooth and low-frequency, so cheap to store coarsely. |
| Catchment | Rivers, lakes, closed basins | A river's size depends on everything upstream. Its elevation depends on the whole path downstream to the sea. |
| Regional | Climate: precipitation, temperature | Rain shadows depend on upwind terrain hundreds of km away. Smooth, cheap to store coarsely. |
| Local | Hillslopes, small tributaries, surface detail | The ground between channels is governed by short-range processes. Given the channels as a boundary condition, it can be reconstructed locally. |

## What the shipped map contains

1. **Coarse uplift / base elevation field.** Something like 10-50 km resolution. Defines continents and ranges.
2. **River network as a graph.** Nodes carry position, elevation and discharge. Only streams above a drainage-area threshold are stored; smaller tributaries are generated on demand and only need to flow downhill into a stored stream.
3. **Lakes and sea level.**
4. **Coarse climate fields.** Precipitation and temperature.
5. **Coarse rock-type field.** A handful of types is enough (see Stylization).
6. **Sparse patches.** Local overrides for authored sites.

Size is a rough guess, but this should be tens of megabytes. For comparison, a full heightmap at about 1 km is 32,768 x 32,768 samples, around 2.1 GB raw at 16 bits. That is not unmanageable, so the main benefit of this design is correct rivers at ground level and a queryable world, more than bytes saved.

## Offline pipeline (does not ship)

1. **Uplift map.** A coarse picture of how fast the land is being pushed up at each place: high along mountain ranges, low over plains, and sinking where there is to be sea. It is a rate, not a height. The heights come out of step 2, as the balance between this pushing up and rivers cutting down. So the uplift map decides where the ranges are, and erosion decides the shape of everything on them. With it goes a picture of where the land and the sea are to begin with: the land starts low and nearly flat, and the sea floor starts where it stays. Painted by hand or derived from a simple plate sketch: a few plates, each drifting one way, with the most uplift where two run into each other. A full plate-tectonics simulation is not needed.
2. **Coarse fluvial erosion.** Stream-power model on a grid of perhaps 2-5 km cells:
   `dz/dt = U - K * A^m * S^n`
   where `U` is uplift, `A` is upstream drainage area, `S` is slope, and `K` is erodibility (varies by rock type). This grows ranges with coherent drainage. It is near-linear per step with an implicit solver.
3. **Climate pass.** Heuristic only: latitude, elevation, and rain shadow from prevailing winds. Precipitation feeds back into discharge, so steps 2 and 3 can be alternated a few times.
4. **Flow routing and graph extraction.** Fill or resolve depressions into lakes, compute flow accumulation, extract the river graph above the area threshold.
5. **Derived maps.** Slope, flow accumulation and deposition fall out of the above and are useful for biomes and for site search.
6. **Export** the items listed in the previous section.

## Runtime local reconstruction

Generated per chunk as the player approaches, deterministic from a seed plus the stored map.

- **Prefer closed-form over iterative.** At steady state the stream-power model gives slope directly: `S = (U/K)^(1/n) * A^(-m/n)`. Terrain height can be built outward from the river graph as a function of distance to the nearest stream, local uplift and rock type. No local simulation loop is needed.
- **Small tributaries** are generated inside the sub-catchment bounded by stored streams and ridges. The catchment is the natural unit of locality.
- **Rivers are carved from the vector graph**, not upsampled from heights. This guarantees they run downhill and have sensible width for their discharge.
- **Avoid a local iterative erosion pass** unless a region really needs it. Iterative sims leave seams at chunk borders unless padded generously.
- **High-altitude views** use the coarse data directly, with detail fading in by distance.
- **Whole numbers only.** Collision has to come out the same on every machine, so everything the game works out from the map is in whole numbers. The offline pipeline can use floating point. Anything that needs powers or roots, such as the slope formula above, is worked out offline and stored.
- **The same land at every size of block.** The ground is drawn in blocks that double in size with distance. A river too narrow for a block does not show in it, but its valley does, and near and far ground have to meet.

## Shape of the map

- The engine's world is flat and wraps both ways, so every cell of the map is the same size and there are no poles. The offline simulation needs no correction for latitude. Its grid wraps at both edges like everything else.
- Cells are a power-of-two number of sectors across, so the map lines up with the sector grid: 8 sectors (2 km) gives 16,384 cells each way, 32 sectors (8 km) gives 4,096.
- Climate runs in bands by how far north or south a place is: warmest along the middle, coldest along the edge where north meets south. From the warmest line to the coldest is 16,777 km. On Earth it is 10,000 km.
- The world's area is about 2.2 times Earth's.

## Stylization layer

The global data stays physically plausible. The local reconstruction function is where art direction lives, and it is deliberately non-physical.

- Exaggerate vertical relief. Real slopes are gentle and read as flat in a game.
- Steepen cliffs and sharpen peaks for strong silhouettes.
- Shape the slope distribution into clear bands for gameplay: walkable, climbable, impassable.
- Use rock type for style. Layered strata are cheap and produce mesas, terraces and cliffs that stylize well.

## Avoiding sameness

One rule set applied everywhere gives one look everywhere: each mountain is mathematically unique and perceptually identical (Kate Compton's "10,000 bowls of oatmeal" problem).

- Vary the inputs by region: rock type, uplift pattern, climate, and the parameters of the local reconstruction itself. Regions should differ in kind, not only in seed.
- Give each region at least one feature that breaks its own rules.
- Boost natural landmarks rather than inventing uniform ones (next section).

## Site search and patches

Because large-scale terrain is fixed after generation, content placement is a search problem over the stored map.

- **Landmark candidates:** topographic prominence and isolation.
- **Reveal and sightlines:** viewshed analysis from likely routes. This is a way to encode composition ideas such as landforms that block a view and then reveal a landmark as the player goes around or over them.
- **Structural queries on the river graph:** for example, a river of a given size in a valley of a given depth, or a pass between two basins.
- **Archetype budget:** tag each landmark with an archetype and enforce spacing per archetype so the same trick does not repeat within a region.
- **Patches:** sparse local height and feature overrides, blended into the reconstructed terrain. Patches must not break drainage; if a patch touches a stored stream, it has to respect that stream's elevation profile.

## What to skip

- Real plate-tectonics simulation.
- Sediment transport and physically calibrated erosion rates.
- Atmospheric circulation modelling.
- Fine hydraulic (droplet-style) erosion. It is the wrong model at kilometre scale and its detail would be hidden by stylized rendering anyway.

## Alternative considered: real planetary data

- Earth elevation including seafloor is available at roughly 450 m (ETOPO, GEBCO). Mars and the Moon have good global data but are crater-dominated; only Earth has river-carved terrain.
- People recognize Earth by its coastlines. Ways to disguise it: shift sea level, invert land and sea, or cut and rearrange regions. Rearranging breaks drainage, which would then need recomputing.
- Current thinking: Earth is more useful as a reference for statistics and detail than as a layout. The simulated route above is the main plan.

## First steps

Proposed order. Each step ends with something to look at or a check that passes. Steps 1 and 2 are built, and the first part of step 3: see "In the game" below.

1. **Generator and pictures.** A tool in the repository that goes from a seed to an uplift map, runs the erosion model with flow routing, lakes and sea level, and writes pictures of relief, rivers and drainage. Resolution is a setting, coarse for quick tries and fine for a real map. Since made a good deal more like land: see "Measuring against Earth" below.
2. **Map file and checks.** Coarse heights, the river graph, lakes and sea level, in named sections so that more can be added. Checks: every river runs downhill to a lake or the sea, nothing loops, and the map is whole across the wrap.
3. **Into the game, coarse.** A land that reads the map: heights from the coarse field, small detail on top, sea as a flat colour.
4. **Rivers at ground level.** Valleys and channels carved from the graph, each river a curve through its stored points.
5. **Later:** small tributaries made at runtime, stylization, patches, site search. Rain and rock type are in the generator already, though the map does not carry them yet.

## What is built

`ersatsz-mapgen` (`src/mapgen`) makes a world from a seed and writes it to a folder, `build/map` unless told otherwise: the map itself (`world.map`) and pictures of the sketch, the relief with its rivers, and the drainage. `--closer E,S,W` adds a picture of the part W km across whose middle is E km east and S km south of the middle of the world. Run it with no arguments for the defaults, or with anything it does not know for the list of settings.

What it does, in order:

- **The sketch.** The crust is in plates (40 unless told otherwise) of very different sizes, each continent or ocean floor and each drifting its own way. The big ones are mostly ocean floor, so that the land comes in several pieces. Where plates close on each other the land is pushed up: a range between two continents with high ground behind it on the one that rides over and a sinking trough beyond it on the other, a coastal range where ocean floor goes under a continent, a broken line of islands between two ocean floors. Where two continents pull apart a long narrow valley sinks. Away from the edges most of a continent hardly moves; some broad parts rise slowly, some sink, and some are lifted late and all together. The rock is softer in some countries than others.
- **The rain.** Winds blow along the latitudes, from the east near the warm middle of the world, from the west half way out, from the east again beyond. Air is wet off the sea and rains itself dry over land, fast where it is pushed up over high ground, so a range has a wet side and a dry side and the middle of a big continent is dry.
- **The wearing.** 150 steps of 200,000 years. Each step, water is routed over the land, the land rises or sinks, each river cuts down towards the water it runs into, harder the more water it has and the softer the rock, and what it cuts it carries and lays down again where it slows. A hollow fills until it spills over its lowest way out, keeps whatever its rivers bring, and is a plain when it is full. In the last 30 steps the late lift happens: too lately for rivers to have cut the lifted ground up, so it stands high and nearly level with steep, cut-up edges.
- **How high.** The heights are scaled when the wearing is done so that a hundredth of the land is above 4,000 m. It goes by a hundredth of the land and not by the one highest place, which can be a freak. Nothing is squeezed: a peak is as far above its neighbours as the wearing left it.
- **What stops a mountain.** Rivers alone do not: a peak in dry country rose to 20 km. Ground that stands above the snow line is worn by ice, faster the higher it stands and the more snow falls on it, so the highest peaks are where the land rises fast, the snow line is high and little snow falls. The snow line is about 4,600 m along the warm middle of the world and falls towards the cold edges. For a while the heights above 4,000 m were squeezed in under a ceiling instead, which blunted exactly the mountains that ought to be the sights of the world; that is gone.
- **The ice and the sea.** Last, and too lately for rivers to mend: ice lay where it was cold enough, towards the north and south edges and on high mountains anywhere. It dug along the valleys whether or not water had a way out below, which rivers cannot do, and scoured broad hollows between; the ground where it was thickest still sags. Then the sea rose, a few tens of metres. Where there was no ice the narrow arms of the sea are taken to have silted up again. What is left is lakes, long inlets on cold coasts, and coasts that are the hills and valleys of dry land with the sea let in.
- **The map file.** Heights in whole metres on the generator's grid, river nodes (place, height of the water, how much water, next node down, lake), and lakes. It is a first try and will change when the game reads it. `world::map_faults` says what is wrong with a map, among other things a river that runs uphill, loses water, comes back on itself or crosses another without meeting it; the generator reads back what it wrote and checks it, and `build.py check` makes a small one.
- **What counts as sea.** Water at or below sea level is sea only if it is joined to open sea. Ground that has sunk below sea level with land all round is a hollow like any other and holds a lake. On the map the floor of such a lake is put just above sea level, so it comes out shallower than it is.
- **How long it takes.** About 8 seconds at 33 km squares, 37 seconds at 16 km, three minutes at 8 km. Not yet run at 2 km. Measuring takes about as long again at 8 km.

### In the game

`ersatsz --scene world` runs the game on the land of `assets/world.map` (or `--map FILE`), beside the made-up land of `--scene land`, which the checks and the pictures they compare still use. `--camera YAW,PITCH,DISTANCE` puts the camera for a picture taken with `--headless --screenshot`.

What is there so far is heights and nothing else:

- **The ground** is as high as the map says at the middle of each of its squares and smooth between them, with no crease at the lines between squares. It is worked out in whole numbers, so it is the same on every machine. The same function gives the pieces that are stood on and the surface that is drawn, at every size of block.
- **The sea** is flat water at sea level, and can be stood on for now.
- **Colour** goes by height alone: grass, bare rock above 3,000 m, snow above 4,500 m.
- **The start** is a place chosen by hand on the world of seed 1, on a high plain under its highest mountains.

What is missing, and shows:

- **Everything smaller than a square.** A square is 8 km, so the ground near at hand is a bare even slope, and a range of mountains is a great smooth swell with no peaks or ridges. This is the next thing to do, and the map does not yet say how rugged each place should be.
- **Rivers and lakes.** Lakes are dry hollows. The map does not yet say which squares are under which lake.
- **The packaged game has no map in it**, and the build server does not fetch files kept with Git LFS, so nothing that is checked or shipped depends on the map yet.

### The world in use

`assets/world.map` is the world the game is to use for now: seed 1 on 8 km squares, with every setting left as it comes. It is kept with Git LFS. To make it again:

    uv run build.py --config release build
    build/linux-x86_64-release/bin/ersatsz-mapgen --seed 1 --across 4096 --out build/world-seed1
    cp build/world-seed1/world.map assets/world.map

The generator works in floating point on several threads, so another machine or another version of it may not make the same file byte for byte. The file that is kept is the world; the generator is how it was come by.

### Choosing a world

`uv run tools/seed_sheet.py` makes one page, `build/seeds/seeds.html`, with a small picture and a few numbers for each of seeds 1 to 30 (or `--seeds 40-99`), on coarse squares so that it is quick. The page can be put in order of any of the numbers. The full pictures and the maps are left beside it, a folder for each seed.

### Measuring against Earth

`uv run tools/measure_map.py build/map/world.map` measures a map and prints each number beside Earth's, measured the same way on squares of the same size from NOAA's ETOPO2 grid of heights (see the top of that file for where to get it and what to keep in mind). Earth's numbers are kept in `tools/earth_measures.json`. They are a guide to what the generator is missing, not a mark to hit.

The first worlds looked like noise: the same texture everywhere. Measured, that was a tenth of neighbouring squares nearly level against Earth's third, half Earth's share of land above 1,000 m, a sixth of its islands, and a roughness that hardly differed from one place to the next. What was added since, each for something the numbers showed missing: still interiors and settling silt for plains, late lift for high level ground, ice and the rising sea for lakes and coasts, rain and soft rock for difference between places, plates of many sizes for land in several pieces.

Seed 1 on 8 km squares, before any of that and now:

| | Before | Now | Earth |
|---|---|---|---|
| Land above 1,000 m | 8% | 27% | 21% |
| Land above 2,000 m | 1.5% | 6.9% | 6.4% |
| Median height of land | 338 m | 433 m | 386 m |
| Neighbouring squares nearly level (under 1 m a km) | 10% | 21% | 34% |
| Relief of the middle 524 km patch | 401 m | 535 m | 614 m |
| Roughness exponent, 10th to 90th percentile of patches | 0.32 to 0.37 | 0.36 to 0.54 | 0.37 to 0.62 |
| Largest land, share of all land | 89% | 34% | 59% |
| Lands of 10,000 to 100,000 sq km, per 100M sq km of land | 5.9 | 20 | 29 |
| Lands of 1,000 to 10,000 sq km, likewise | 18 | 39 | 108 |
| Median distance from land to the sea | 861 km | 675 km | 384 km |
| Coast in the middle coastal patch, lengths of its side | 1.9 | 2.7 | 2.9 |
| Land in a hollow deeper than 10 m | 0% | 0.9% | up to 9% |
| Lakes on the map | 1 | 1,507 | |

The same world on 16 km squares has 36% of neighbouring squares nearly level against Earth's 39% at that size: how level the land measures still depends on the grid, more than Earth's does.

Still unlike Earth, and known:

- **Hollows.** Earth has several per cent of its land in basins with no way out, mostly dry. Here every hollow fills and spills, as if it rained enough everywhere. Dry basins need lakes that lose water to the air.
- **Islands.** About half as many small ones as Earth has for its land.
- **Ranges follow plate edges**, which are curved now but smooth. Nothing yet folds or breaks a range.
- **Lakes smaller than a square are not there.** Most real lakes are. The map will need to say where lake country is and leave the lakes to the game.
- **One seed differs a good deal from another** in how much land is high and how much of it is in one piece.

Found along the way:

- **The grid is the limit of what the map knows.** Closer in than a few squares there is nothing but squares and rivers running from one to the next. Everything finer is for the game to make.
- **Rivers left to themselves leave no lakes.** Every hollow silts up or has its brim cut through. All the lakes here are from the ice, from ground that sinks, or from late lift damming a valley.
- **Letting the sea rise a lot makes every coast a drowned valley.** On level plains a rise of a hundred metres floods far inland along every stream. In the world it is held to a few tens of metres, and rivers are taken to have filled their valleys back in except on cold coasts.
- **A stream in dry country must not drop its load much more readily than one in wet.** When it did, dry land came out rough from each square to the next.

## Open questions

- Where the uplift map comes from at first: made from the seed as plates, which is what is built, or painted.
- Resolution of the offline sim and the drainage-area threshold for stored rivers. For now the threshold is a setting, 5,000 square km.
- Dry basins: lakes that lose water to the air and do not spill.
- How the map says where there are lakes too small for its grid.
- How much vertical exaggeration, and whether it varies by region.
- Whether any regions get a higher-resolution offline pass (10-30 m) instead of pure runtime reconstruction.
- Patch format and blending rules.
- Chunk size, seeding scheme, and level-of-detail transitions between coarse and reconstructed terrain.
- How ocean floor is handled, if it is ever visible or reachable.

## References

- Cordonnier et al., 2016. "Large Scale Terrain Generation from Tectonic Uplift and Fluvial Erosion."
- Génevaux et al., 2013. "Terrain Generation Using Procedural Models Based on Hydrology."
- Kate Compton, "So you want to build a generator" (the oatmeal problem).
- ETOPO and GEBCO global relief datasets.
