-- The outside of a dungeon: the cutting that leads down to it, and a tower that can be
-- seen from far away. It depends only on the land and on the size of the ground
-- that the dungeon claims. Positions are in cells from the dungeon's object: east, up and
-- south. docs/world.md says more.

local lattice = require("@game/dungeon/lattice")
local types = require("@dungeon")

local outside = {}

-- With what the scripts of the inside need.
export type Outside = types.Outside & {
    -- The middle of the bottom edge of the entrance, from the lowest corner of the inside.
    entrance_cell: vector,
    -- The way out leads here, on the ground.
    exit: vector,
}

-- The walls of the cutting are measured this far apart. The claim starts on a multiple
-- of it, so the hole for the cutting is made of whole blocks of land.
local STEP = 8
local HALF_WIDTH = 4
local WALL = 4
-- The walls are this much higher than the ground beside them.
local KERB = 2
-- The least ground above the rooms.
local COVER = 6
-- Leaves room for a start room three floors high.
local ENTRANCE_FLOORS_BELOW_TOP = 3
local MAX_LENGTH = 128
local MAX_UNEVEN = 16
local MAX_ENTRANCE_UNEVEN = 2
local ROCK_BELOW = 8

local BASE_WIDTH, BASE_HEIGHT = 20, 8
local SHAFT_WIDTH, SHAFT_HEIGHT = 12, 72
local CAP_WIDTH, CAP_HEIGHT = 16, 4
local TOWER_OFFSET = HALF_WIDTH + WALL + 8 + BASE_WIDTH // 2

-- The way out leads to the ground beside the west end of the cutting.
local EXIT_EAST = 8
local EXIT_SOUTH = HALF_WIDTH + WALL + 8
-- A walk to the dungeon ends this far west of the cutting.
local APPROACH = 6
local BIND_POINT_BESIDE = 4
-- In metres. Part of a bind point is below the ground, which may slope.
local BIND_POINT_SIZE = vector.create(0.5, 1.75, 0.5)
local BIND_POINT_DEPTH = 1

local function align(at: number): number
    return at // STEP * STEP
end

local function make_point(east: number, south: number): vector
    return vector.create(east, 0, south)
end

-- Measures every `step` cells, and at the far edges. Returns the lowest and the highest.
local function measure_points(
    land: types.Land,
    west: number,
    north: number,
    east: number,
    south: number,
    step: number
): (number, number)
    local lowest, highest = math.huge, -math.huge
    local x = west
    while x <= east do
        local z = north
        while z <= south do
            local height = land:get_height(x, z)
            lowest, highest = math.min(lowest, height), math.max(highest, height)
            z = if z == south then z + 1 else math.min(z + step, south)
        end
        x = if x == east then x + 1 else math.min(x + step, east)
    end
    return lowest, highest
end

-- Returns the length of the cutting and the height of its west end, if the ground suits
-- one. A longer cutting starts on other ground, so this repeats until it fits.
local function find_cutting_size(land: types.Land, entrance: vector): (number?, number)
    local length = 2 * ENTRANCE_FLOORS_BELOW_TOP * lattice.FLOOR_CELLS
    for _ = 1, 8 do
        local west = entrance.x - length
        local lowest, highest = land:measure(
            make_point(west, entrance.z - HALF_WIDTH),
            make_point(west + land.block, entrance.z + HALF_WIDTH)
        )
        local ramp_top = math.ceil(highest)
        local needed = (2 * (ramp_top - entrance.y) + STEP - 1) // STEP * STEP
        if needed > MAX_LENGTH or ramp_top <= entrance.y or highest - lowest > MAX_ENTRANCE_UNEVEN then
            return nil, 0
        end
        if needed <= length then
            return length, ramp_top
        end
        length = needed
    end
    return nil, 0
end

-- From the bottom up.
local function make_tower(land: types.Land, east: number, south: number): { types.Part }
    local half = BASE_WIDTH // 2
    local lowest, highest = measure_points(land, east - half, south - half, east + half, south + half, 4)
    local foot = math.floor(lowest) - 4
    local base = math.ceil(highest) + BASE_HEIGHT
    local function make_block(width: number, bottom: number, top: number): types.Part
        return {
            shape = "box",
            low = vector.create(east - width // 2, bottom, south - width // 2),
            size = vector.create(width, top - bottom, width),
        }
    end
    return {
        make_block(BASE_WIDTH, foot, base),
        make_block(SHAFT_WIDTH, base, base + SHAFT_HEIGHT),
        make_block(CAP_WIDTH, base + SHAFT_HEIGHT, base + SHAFT_HEIGHT + CAP_HEIGHT),
    }
end

-- The height that a dungeon stands above the highest ground under it.
outside.HEIGHT = BASE_HEIGHT + SHAFT_HEIGHT + CAP_HEIGHT

-- The ground that a dungeon needs: its rooms, of `shape` columns and floors, and enough
-- for a cutting on ground that rises a little.
function outside.get_claim(shape: vector): types.Claim
    local rooms = shape * lattice.SPOT_CELLS
    return {
        size = vector.create(rooms.x + MAX_LENGTH, 0, rooms.z),
        uneven = 80,
        height = outside.HEIGHT,
    }
end

-- Fits a dungeon into the ground that it claims, always the same way. Returns nothing if
-- the ground is unsuitable.
function outside.make(place: types.Place, land: types.Land, shape: vector, has_bind_point: boolean): Outside?
    local rooms = shape * lattice.SPOT_CELLS
    if place.size.x < rooms.x + MAX_LENGTH or place.size.z < rooms.z then
        return nil
    end
    local entrance_cell = vector.create(
        0,
        (shape.y - ENTRANCE_FLOORS_BELOW_TOP) * lattice.FLOOR_CELLS,
        shape.z // 2 * lattice.COLUMN_CELLS + lattice.COLUMN_CELLS // 2
    )
    -- The rooms are at the east end. It is the cutting that must be aligned, not the rooms.
    local cutting_offset = entrance_cell.z - HALF_WIDTH
    local corner = make_point(align(place.size.x - rooms.x), align(cutting_offset) - cutting_offset)
    local lowest = land:measure(corner, corner + make_point(rooms.x + WALL, rooms.z))
    local inside = {
        low = vector.create(corner.x, math.floor(lowest) - COVER - rooms.y, corner.z),
        size = rooms,
    }
    local entrance = inside.low + entrance_cell
    local north = entrance.z - HALF_WIDTH - WALL
    local south = entrance.z + HALF_WIDTH + WALL
    local length, ramp_top = find_cutting_size(land, entrance)
    if not length then
        return nil
    end
    local west = entrance.x - length
    local low_ground, high_ground = measure_points(land, west, north, entrance.x, south, STEP)
    if
        high_ground - low_ground > MAX_UNEVEN
        or land:has_wall(make_point(west, north), make_point(entrance.x + WALL, south))
    then
        return nil
    end

    local parts: { types.Part } = {}
    local function add_stone(low: vector, high: vector, shape_name: "box" | "ramp")
        local part: types.Part = { shape = shape_name, low = low, size = high - low, high_side = "west" }
        table.insert(parts, part)
    end
    local bottom = entrance.y - ROCK_BELOW
    add_stone(
        vector.create(west, entrance.y, entrance.z - HALF_WIDTH),
        vector.create(entrance.x, ramp_top, entrance.z + HALF_WIDTH),
        "ramp"
    )
    add_stone(
        vector.create(west, bottom, entrance.z - HALF_WIDTH),
        vector.create(entrance.x, entrance.y, entrance.z + HALF_WIDTH),
        "box"
    )
    local highest_wall = -math.huge
    for east = west, entrance.x - 1, STEP do
        local _, highest = land:measure(make_point(east, north), make_point(east + STEP, south))
        local ramp = ramp_top - (ramp_top - entrance.y) * (east - west) // length
        local top = math.max(math.ceil(highest), ramp) + KERB
        highest_wall = math.max(highest_wall, top)
        add_stone(
            vector.create(east, bottom, north),
            vector.create(east + STEP, top, entrance.z - HALF_WIDTH),
            "box"
        )
        add_stone(
            vector.create(east, bottom, entrance.z + HALF_WIDTH),
            vector.create(east + STEP, top, south),
            "box"
        )
    end
    local roof = inside.low.y + rooms.y
    local _, highest_back = land:measure(make_point(entrance.x, north), make_point(entrance.x + WALL, south))
    local back_top = math.ceil(highest_back) + KERB
    if back_top > roof then
        add_stone(
            vector.create(entrance.x, roof, north),
            vector.create(entrance.x + WALL, back_top, south),
            "box"
        )
    end
    local tower = make_tower(land, entrance.x - length // 2, entrance.z - TOWER_OFFSET)
    table.move(tower, 1, #tower, #parts + 1, parts)

    local exit_east, exit_south = west + EXIT_EAST, entrance.z + EXIT_SOUTH
    local _, highest_exit = measure_points(land, exit_east - 2, exit_south - 2, exit_east + 2, exit_south + 2, 2)
    local exit = vector.create(exit_east, math.ceil(highest_exit), exit_south)

    local objects: { types.Object } = {}
    if has_bind_point then
        -- North of the cutting, because the way out is to the south. The tower is
        -- further along.
        local beside = north - BIND_POINT_BESIDE
        table.insert(objects, {
            kind = "bind_point",
            at = vector.create(west, land:get_height(west, beside) - BIND_POINT_DEPTH, beside),
            values = { box = BIND_POINT_SIZE },
        })
    end

    return {
        inside = inside,
        parts = parts,
        holes = {
            {
                low = vector.create(west, entrance.y, entrance.z - HALF_WIDTH),
                size = vector.create(length, highest_wall - entrance.y, 2 * HALF_WIDTH),
            },
        },
        blocked = {
            { low = make_point(west, north), size = make_point(length + WALL, south - north) },
            { low = make_point(tower[1].low.x, tower[1].low.z), size = make_point(BASE_WIDTH, BASE_WIDTH) },
        },
        entrance = vector.create(west - APPROACH, land:get_height(west - APPROACH, entrance.z), entrance.z),
        objects = objects,
        -- For the dungeon's object, in metres from it.
        values = {
            exit = exit * lattice.CELL_METRES,
            inside_from = inside.low * lattice.CELL_METRES,
            inside_size = rooms * lattice.CELL_METRES,
        },
        entrance_cell = entrance_cell,
        exit = exit,
    }
end

return outside
