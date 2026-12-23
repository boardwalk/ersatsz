"""Measure a map from the generator, and compare it with Earth.

    uv run tools/measure_map.py build/map/world.map
    uv run tools/measure_map.py --earth ETOPO2v2c_i2_LSB.bin   measure Earth again

The numbers say how much a world has of each kind of land: level ground, high ground,
islands and land far from the sea, and how much places differ from each other. They help
to find what the generator is missing. They are not a goal, because a good world can
differ from Earth.

The same code measures both worlds, on squares of the same size, because most of the
numbers depend on that size. Our world has about 2.2 times Earth's surface, so the
numbers are shares, or counts for each 100 million square kilometres of land.

Earth's numbers are in tools/earth_measures.json, for squares of 8.2, 16.4 and 32.8 km,
which are the sizes of a grid of 4096, 2048 and 1024 squares across. A finer map is
averaged down to 4096. The numbers come from NOAA's ETOPO2v2c height grid (two arc
minutes for each cell, cell registered, 16-bit little endian), which is not in the
repository:

    https://www.ngdc.noaa.gov/mgg/global/relief/ETOPO2/ETOPO2v2-2006/ETOPO2v2c/raw_binary/ETOPO2v2c_i2_LSB.zip

Limits of Earth's numbers:

  - Land south of 60 degrees south is left out, because Antarctica's ice would count as
    high, smooth land. Greenland's ice is included.
  - The grid has the surfaces of lakes, not their beds, so lakes do not count as
    hollows. The hollows are mostly dry basins without an outlet, and false pits where
    a narrow valley is smaller than the squares. Most of the small ones are false.
  - Everything above sea level counts as land, so the Caspian Sea and the low ground
    around it count as sea.
"""

import heapq
import json
import struct
import sys
from pathlib import Path

import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree

WORLD_KM = 33554.432
PATCH_KM = WORLD_KM / 64  # 524 km, the size of the patches that are compared
LAGS_KM = WORLD_KM / 256  # 131 km, the longest distance for measuring roughness
EARTH_RADIUS_KM = 6371.0
EARTH_SOUTH_LIMIT = -60.0  # degrees
REFERENCE = Path(__file__).with_name("earth_measures.json")
SIZES = (4096, 2048, 1024)  # the grid sizes that Earth is measured for

# The printed rows: key, description and number of decimal places.
ROWS = [
    ("", "THE WHOLE WORLD", 0),
    ("land", "land, % of the surface", 1),
    ("height_mean", "mean height of land, m", 0),
    ("height_median", "median height of land, m", 0),
    ("above_1000", "land above 1,000 m, %", 1),
    ("above_2000", "land above 2,000 m, %", 1),
    ("above_4000", "land above 4,000 m, %", 2),
    ("shelf", "sea shallower than 200 m, %", 1),
    ("largest", "largest land, % of all land", 0),
    ("lands_large", "lands of 100,000 to 1M sq km, per 100M sq km of land", 1),
    ("lands_medium", "lands of 10,000 to 100,000 sq km, per 100M sq km", 1),
    ("lands_small", "lands of 1,000 to 10,000 sq km, per 100M sq km", 1),
    ("to_sea", "median distance from land to the sea, km", 0),
    ("near_sea", "land within 200 km of the sea, %", 1),
    ("near_land", "sea within 200 km of land, %", 1),
    ("hollow_10", "land in a hollow deeper than 10 m, %", 2),
    ("hollow_50", "land in a hollow deeper than 50 m, %", 2),
    ("hollows_large", "hollows over 10,000 sq km (10 m deep), per 100M sq km", 1),
    ("hollows_medium", "hollows of 1,000 to 10,000 sq km, per 100M sq km", 1),
    ("", "NEIGHBOURING SQUARES OF LAND", 0),
    ("level", "nearly level (under 1 m a km), %", 1),
    ("slope_median", "median slope, m a km", 1),
    ("slope_90", "slope of the steepest tenth, m a km", 1),
    ("", "DIFFERENCES BETWEEN PATCHES OF LAND, 524 KM ACROSS", 0),
    ("level_10", "nearly level ground, %: a rugged patch (10th percentile)", 1),
    ("level_50", "   the middle patch", 1),
    ("level_90", "   a smooth patch (90th percentile)", 1),
    ("relief_10", "relief, m: a smooth patch", 0),
    ("relief_50", "   the middle patch", 0),
    ("relief_90", "   a rugged patch", 0),
    ("rough_10", "roughness exponent: 10th percentile", 2),
    ("rough_50", "   the middle patch", 2),
    ("rough_90", "   90th percentile", 2),
    ("", "PATCHES ON THE COAST, 524 KM ACROSS", 0),
    ("coast_50", "coast, lengths of the patch's side: the middle patch", 1),
    ("coast_90", "   an intricate patch (90th percentile)", 1),
    ("pieces_50", "separate lands: the middle patch", 0),
    ("pieces_90", "   an intricate patch", 0),
]


def measure_patches(patches: list[np.ndarray], square_km: float) -> dict[str, float]:
    """Measure square patches of heights in metres, on squares `square_km` across."""
    lags = [lag for lag in (1, 2, 4, 8, 16) if lag * square_km <= LAGS_KM * 1.01]
    level, relief, rough, slopes = [], [], [], []
    coast, pieces = [], []
    for heights in patches:
        land = heights > 0
        share = land.mean()
        if 0.15 <= share <= 0.85:
            edges = (land[:, 1:] != land[:, :-1]).sum() + (land[1:, :] != land[:-1, :]).sum()
            coast.append(edges / len(heights))
            pieces.append(ndimage.label(land)[1])
        if share < 0.9:
            continue

        def find_steps(lag: int) -> np.ndarray:
            east = (heights[:, lag:] - heights[:, :-lag])[land[:, lag:] & land[:, :-lag]]
            south = (heights[lag:, :] - heights[:-lag, :])[land[lag:, :] & land[:-lag, :]]
            return np.concatenate([east, south])

        slope = np.abs(find_steps(1)) / square_km
        slopes.append(slope)
        level.append((slope < 1.0).mean() * 100)
        over = heights[land]
        relief.append(np.percentile(over, 95) - np.percentile(over, 5))
        rms = [np.sqrt(np.mean(find_steps(lag) ** 2)) + 1e-3 for lag in lags]
        rough.append(np.polyfit(np.log(lags), np.log(rms), 1)[0])
    every = np.concatenate(slopes)
    measures = {
        "level": (every < 1.0).mean() * 100,
        "slope_median": np.median(every),
        "slope_90": np.percentile(every, 90),
    }
    for name, values in (("level", level), ("relief", relief), ("rough", rough)):
        for part in (10, 50, 90):
            measures[f"{name}_{part}"] = np.percentile(values, part)
    for name, values in (("coast", coast), ("pieces", pieces)):
        for part in (50, 90):
            measures[f"{name}_{part}"] = np.percentile(values, part)
    return {key: float(value) for key, value in measures.items()}


def fill_hollows(heights: np.ndarray, land: np.ndarray, wrap_rows: bool) -> np.ndarray:
    """Return the water level on the land if every hollow were filled to its edge."""
    rows, columns = heights.shape
    shore = ~land & ndimage.binary_dilation(land, structure=np.ones((3, 3)), border_value=0)
    heap = [(0.0, int(row), int(column)) for row, column in zip(*np.nonzero(shore))]
    heapq.heapify(heap)
    ground = heights.astype(float).tolist()
    done = (~land).tolist()
    level = np.zeros(heights.shape).tolist()
    while heap:
        water, row, column = heapq.heappop(heap)
        for south in (-1, 0, 1):
            for east in (-1, 0, 1):
                beside_row = row + south
                beside_column = (column + east) % columns
                if wrap_rows:
                    beside_row %= rows
                elif not 0 <= beside_row < rows:
                    continue
                if done[beside_row][beside_column]:
                    continue
                done[beside_row][beside_column] = True
                stands = max(water, ground[beside_row][beside_column])
                level[beside_row][beside_column] = stands
                heapq.heappush(heap, (stands, beside_row, beside_column))
    return np.array(level)


def measure_joined_sizes(mask: np.ndarray, wrap_rows: bool) -> np.ndarray:
    """Count the cells in each connected piece of the mask, largest first.

    The east and west edges are connected, and with `wrap_rows` also the north and
    south.
    """
    labels, count = ndimage.label(mask, structure=np.ones((3, 3)))
    parent = list(range(count + 1))

    def find_root(label: int) -> int:
        while parent[label] != label:
            parent[label] = parent[parent[label]]
            label = parent[label]
        return label

    def join(one_side: np.ndarray, other_side: np.ndarray) -> None:
        for shift in (-1, 0, 1):
            for a, b in zip(one_side, np.roll(other_side, shift)):
                if a and b:
                    parent[find_root(int(a))] = find_root(int(b))

    join(labels[:, 0], labels[:, -1])
    if wrap_rows:
        join(labels[0, :], labels[-1, :])
    roots = np.array([find_root(label) for label in range(count + 1)])
    sizes = np.bincount(roots[labels.ravel()], minlength=count + 1)[1:]
    return np.sort(sizes[sizes > 0])[::-1]


def measure_world(
    heights: np.ndarray,
    counted: np.ndarray,
    cell_km2: float,
    wrap_rows: bool,
    find_distance,
) -> dict[str, float]:
    """Measure a whole world, as a grid of cells of equal area.
    `find_distance(from_mask, to_mask)` returns the distance in km from each cell of the
    first to the nearest cell of the second."""
    land = (heights > 0) & counted
    sea = (heights <= 0) & counted
    land_km2 = land.sum() * cell_km2
    each = 100e6 / land_km2
    over = heights[land]
    measures = {
        "land": land.sum() / counted.sum() * 100,
        "height_mean": over.mean(),
        "height_median": np.median(over),
        "above_1000": (over > 1000).mean() * 100,
        "above_2000": (over > 2000).mean() * 100,
        "above_4000": (over > 4000).mean() * 100,
        "shelf": (heights[sea] > -200).mean() * 100,
    }

    lands = measure_joined_sizes(land, wrap_rows) * cell_km2
    measures["largest"] = lands[0] / land_km2 * 100
    # A plain count, for choosing between worlds. The others are for each 100M sq km of
    # land.
    measures["lands_huge"] = (lands >= 1e6).sum()
    for name, least, most in (("large", 1e5, 1e6), ("medium", 1e4, 1e5), ("small", 1e3, 1e4)):
        measures[f"lands_{name}"] = ((lands >= least) & (lands < most)).sum() * each

    around = np.ones((3, 3))
    to_sea = find_distance(land, sea & ndimage.binary_dilation(land, structure=around))
    measures["to_sea"] = np.median(to_sea)
    measures["near_sea"] = (to_sea < 200).mean() * 100
    to_land = find_distance(sea, land & ndimage.binary_dilation(sea, structure=around))
    measures["near_land"] = (to_land < 200).mean() * 100

    depth = np.where(land, fill_hollows(heights, land, wrap_rows) - heights, 0)
    measures["hollow_10"] = (depth > 10).sum() / land.sum() * 100
    measures["hollow_50"] = (depth > 50).sum() / land.sum() * 100
    hollows = measure_joined_sizes(depth > 10, wrap_rows) * cell_km2
    measures["hollows_large"] = (hollows >= 1e4).sum() * each
    measures["hollows_medium"] = ((hollows >= 1e3) & (hollows < 1e4)).sum() * each
    return {key: float(value) for key, value in measures.items()}


def read_map(path: Path) -> np.ndarray:
    """Read the heights of a map file, in metres, row by row from the north-west."""
    data = path.read_bytes()
    if data[:8] != b"ERSATSZM":
        sys.exit(f"measure_map.py: {path} is not a map")
    _, across, _, sections = struct.unpack_from("<IiQI", data, 8)
    for section in range(sections):
        at = 28 + section * 24
        name = data[at : at + 8].rstrip(b"\0")
        start, size = struct.unpack_from("<QQ", data, at + 8)
        if name == b"heights":
            heights = np.frombuffer(data[start : start + size], dtype="<i2")
            return heights.reshape(across, across).astype(np.float64)
    sys.exit(f"measure_map.py: {path} has no heights")


def measure_ours(path: Path) -> tuple[int, dict[str, float]]:
    heights = read_map(path)
    across = len(heights)
    if across < SIZES[-1]:
        sys.exit(f"measure_map.py: the map must be at least {SIZES[-1]} squares across")
    while across > SIZES[0]:
        across //= 2
        heights = heights.reshape(across, 2, across, 2).mean(axis=(1, 3))
    square_km = WORLD_KM / across
    side = across // 64
    patches = [
        heights[row : row + side, column : column + side]
        for row in range(0, across, side)
        for column in range(0, across, side)
    ]
    measures = measure_patches(patches, square_km)

    middles = (np.arange(across) + 0.5) * square_km
    south, east = np.meshgrid(middles, middles, indexing="ij")
    places = np.stack([east, south], axis=-1)

    def find_distance(from_mask: np.ndarray, to_mask: np.ndarray) -> np.ndarray:
        return cKDTree(places[to_mask], boxsize=WORLD_KM).query(places[from_mask])[0]

    everything = np.ones(heights.shape, dtype=bool)
    measures |= measure_world(heights, everything, square_km**2, True, find_distance)
    return across, measures


def measure_earth(raw: np.ndarray, across: int) -> dict[str, float]:
    """Measure Earth on the squares that a grid `across` squares wide has in our world."""
    square_km = WORLD_KM / across
    cell = 360 / raw.shape[1]  # degrees
    fine = max(2, round(square_km / 4.1))  # samples across a square

    def read_samples(latitude: np.ndarray, longitude: np.ndarray) -> np.ndarray:
        row = (90 - latitude) / cell - 0.5
        column = ((longitude + 180) % 360) / cell - 0.5
        row_0 = np.clip(np.floor(row).astype(int), 0, raw.shape[0] - 2)
        column_0 = np.floor(column).astype(int)
        south = np.clip(row - row_0, 0, 1)
        east = column - column_0
        column_0 %= raw.shape[1]
        column_1 = (column_0 + 1) % raw.shape[1]
        return (
            raw[row_0, column_0] * (1 - south) * (1 - east)
            + raw[row_0, column_1] * (1 - south) * east
            + raw[row_0 + 1, column_0] * south * (1 - east)
            + raw[row_0 + 1, column_1] * south * east
        )

    # Patches: flat squares on the globe, evenly spread.
    side = across // 64
    count = int(4 * np.pi * EARTH_RADIUS_KM**2 / PATCH_KM**2)
    number = np.arange(count) + 0.5
    middle_latitude = np.arcsin(1 - 2 * number / count)
    middle_longitude = (np.pi * (1 + 5**0.5) * number) % (2 * np.pi) - np.pi
    offsets = ((np.arange(side * fine) + 0.5) / fine - side / 2) * square_km
    east, north = np.meshgrid(offsets, -offsets)
    away = np.hypot(east, north) + 1e-9
    angle = away / EARTH_RADIUS_KM
    patches = []
    for at_latitude, at_longitude in zip(middle_latitude, middle_longitude):
        if np.degrees(at_latitude) < EARTH_SOUTH_LIMIT:
            continue
        latitude = np.arcsin(
            np.cos(angle) * np.sin(at_latitude) + north * np.sin(angle) * np.cos(at_latitude) / away
        )
        longitude = at_longitude + np.arctan2(
            east * np.sin(angle),
            away * np.cos(at_latitude) * np.cos(angle) - north * np.sin(at_latitude) * np.sin(angle),
        )
        heights = read_samples(np.degrees(latitude), np.degrees(longitude))
        patches.append(heights.reshape(side, fine, side, fine).mean(axis=(1, 3)).round())
    measures = measure_patches(patches, square_km)

    # The whole world: cells of equal area, evenly spaced from east to west, and by the
    # sine of the latitude from north to south.
    rows = round((2 * np.pi * EARTH_RADIUS_KM**2 / square_km**2) ** 0.5)
    columns = rows * 2
    heights = np.zeros((rows, columns))
    for down in (np.arange(fine) + 0.5) / fine:
        for along in (np.arange(fine) + 0.5) / fine:
            latitude = np.degrees(np.arcsin(1 - 2 * (np.arange(rows) + down) / rows))
            longitude = -180 + 360 * (np.arange(columns) + along) / columns
            heights += read_samples(*np.meshgrid(latitude, longitude, indexing="ij"))
    heights = (heights / fine**2).round()
    latitude = np.arcsin(1 - 2 * (np.arange(rows) + 0.5) / rows)
    longitude = np.radians(-180 + 360 * (np.arange(columns) + 0.5) / columns)
    latitude, longitude = np.meshgrid(latitude, longitude, indexing="ij")
    places = np.stack(
        [
            np.cos(latitude) * np.cos(longitude),
            np.cos(latitude) * np.sin(longitude),
            np.sin(latitude),
        ],
        axis=-1,
    )

    def find_distance(from_mask: np.ndarray, to_mask: np.ndarray) -> np.ndarray:
        chord = cKDTree(places[to_mask]).query(places[from_mask])[0]
        return 2 * EARTH_RADIUS_KM * np.arcsin(np.clip(chord / 2, 0, 1))

    counted = np.degrees(latitude) > EARTH_SOUTH_LIMIT
    cell_km2 = 4 * np.pi * EARTH_RADIUS_KM**2 / (rows * columns)
    measures |= measure_world(heights, counted, cell_km2, False, find_distance)
    return measures


def main() -> None:
    if len(sys.argv) == 3 and sys.argv[1] == "--earth":
        raw = np.fromfile(sys.argv[2], dtype="<i2")
        if raw.size != 5400 * 10800:
            sys.exit("measure_map.py: the file is not the ETOPO2v2c grid; see the top of this script")
        raw = raw.reshape(5400, 10800).astype(np.float32)
        earth = {str(across): measure_earth(raw, across) for across in SIZES}
        REFERENCE.write_text(json.dumps(earth, indent=1) + "\n")
        print(f"wrote {REFERENCE}")
        return
    if len(sys.argv) != 2 or sys.argv[1].startswith("-"):
        sys.exit(__doc__)

    across, ours = measure_ours(Path(sys.argv[1]))
    earth = json.loads(REFERENCE.read_text())[str(across)]
    print(f"on squares of {WORLD_KM / across:.1f} km{'':35s}       ours     Earth")
    for key, what, places in ROWS:
        if not key:
            print(f"\n{what}")
            continue
        print(f"  {what:62s} {ours[key]:9.{places}f} {earth[key]:9.{places}f}")


if __name__ == "__main__":
    main()
