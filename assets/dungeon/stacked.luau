-- A dungeon made by hand, to try out rooms around a chasm: one large space with an
-- endless pit, which the way through crosses on three storeys. It is the same for
-- every seed. docs/stacked-dungeons.md has the idea.

local lattice = require("./lattice")
local types = require("@dungeon")

type Box = types.Box
type Side = types.Side

local stacked = {}

stacked.SHAPE = vector.create(4, 11, 5)

local cell = vector.create

-- The heights of the storeys, from the top. The entrance is on the second.
local TOP = 76
local ENTRANCE = 64
local MIDDLE = 52
local BOTTOM = 40

local PIT_HEIGHT = 8
local WALKWAY_THICKNESS = 2
local DOORWAY_HEIGHT = 9
local CHEST_SIZE = cell(2, 1.5, 2)
local BIND_POINT_SIZE = cell(1, 2.5, 1)

-- The line from west to east through the entrance. Most positions from north to
-- south are given from here.
local Z = 100

-- Makes a box from the ends of its sides, with `south` and `north` from Z.
local function make_box(west: number, east: number, low: number, high: number, north: number, south: number): Box
    return { low = cell(west, low, Z + north), size = cell(east - west, high - low, south - north) }
end

-- Three openings, too narrow to go through.
local function make_slits(west: number, east: number, low: number, high: number, north: number): { Box }
    local slits = {}
    for index = 0, 2 do
        slits[index + 1] = make_box(west, east, low, high, north + 2 * index, north + 2 * index + 1)
    end
    return slits
end

type Room = { name: string, air: { Box }, spawners: { vector } }

local function get_cell(x: number, y: number, z: number): vector
    return cell(x, y, Z + z)
end

local function make_rooms(): { Room }
    local exit_air = {
        make_box(110, 146, BOTTOM, 51, -26, 0),
        make_box(108, 110, BOTTOM, BOTTOM + DOORWAY_HEIGHT, -17, -11),
    }
    for _, north in { -25, -8 } do
        for _, slit in make_slits(108, 110, BOTTOM + 2, 48, north) do
            table.insert(exit_air, slit)
        end
    end
    -- The start is first, and the goal second.
    return {
        {
            name = "lookout",
            air = { make_box(20, 50, ENTRANCE, 75, -12, 12), make_box(50, 52, ENTRANCE, 73, -9, 9) },
            spawners = {},
        },
        {
            name = "exit room",
            air = exit_air,
            spawners = { get_cell(128, BOTTOM, -18), get_cell(136, BOTTOM, -6) },
        },
        {
            -- Its windows look down on the walkways.
            name = "window gallery",
            air = {
                make_box(28, 124, ENTRANCE, 75, -42, -30),
                make_box(28, 36, ENTRANCE, 73, -30, -12),
                make_box(58, 66, ENTRANCE + 2, 73, -30, -28),
                make_box(74, 82, ENTRANCE + 2, 73, -30, -28),
                make_box(90, 98, ENTRANCE + 2, 73, -30, -28),
            },
            spawners = { get_cell(104, ENTRANCE, -36) },
        },
        {
            name = "tall hall",
            air = {
                make_box(110, 146, ENTRANCE, 87, -28, 14),
                make_box(108, 110, ENTRANCE, 73, -3, 3),
                make_box(114, 122, ENTRANCE, 73, -30, -28),
                make_box(108, 110, TOP, TOP + DOORWAY_HEIGHT, 8, 14),
            },
            spawners = { get_cell(128, ENTRANCE, -10), get_cell(122, TOP, 11) },
        },
        {
            -- Above the lookout, with a hole in its floor.
            name = "key room",
            air = {
                make_box(22, 50, TOP, 87, -12, 16),
                make_box(50, 52, TOP, TOP + DOORWAY_HEIGHT, 8, 14),
                make_box(50, 52, TOP + 2, TOP + DOORWAY_HEIGHT, -8, 2),
                make_box(40, 46, 75, TOP, -8, -2),
            },
            spawners = { get_cell(32, TOP, 4) },
        },
        {
            name = "south room",
            air = {
                make_box(110, 146, MIDDLE, 63, -2, 26),
                make_box(108, 110, MIDDLE, MIDDLE + DOORWAY_HEIGHT, 18, 24),
                make_box(108, 110, MIDDLE + 2, MIDDLE + DOORWAY_HEIGHT, 2, 12),
            },
            spawners = { get_cell(134, MIDDLE, 10), get_cell(116, MIDDLE, 8) },
        },
        {
            name = "north room",
            air = {
                make_box(60, 124, MIDDLE, 63, -42, -30),
                make_box(110, 120, MIDDLE, 61, -30, -2),
                make_box(108, 110, MIDDLE + 2, 61, -22, -12),
                make_box(74, 92, MIDDLE, 61, -30, -28),
            },
            spawners = { get_cell(100, MIDDLE, -36), get_cell(70, MIDDLE, -33) },
        },
        {
            -- Under the north room, and open to it at the side of the ramp.
            name = "low room",
            air = {
                make_box(26, 60, BOTTOM, 63, -42, -30),
                make_box(60, 100, BOTTOM, 51, -42, -30),
                make_box(80, 86, BOTTOM, BOTTOM + DOORWAY_HEIGHT, -30, -28),
            },
            spawners = { get_cell(94, BOTTOM, -36), get_cell(48, BOTTOM, -33) },
        },
        {
            name = "chasm",
            air = { make_box(52, 108, 0, 87, -28, 28) },
            spawners = {
                get_cell(76, ENTRANCE, 0),
                get_cell(94, ENTRANCE, 0),
                get_cell(80, TOP, 11),
                get_cell(96, MIDDLE, 21),
                get_cell(83, BOTTOM, 4),
                get_cell(98, BOTTOM, -14),
            },
        },
    }
end

local function add_block(level: types.Level, box: Box)
    local part: types.Part = { shape = "box", low = box.low, size = box.size }
    table.insert(level.parts, part)
end

local function add_ramp(level: types.Level, box: Box, high_side: Side)
    local part: types.Part = { shape = "ramp", low = box.low, size = box.size, high_side = high_side }
    table.insert(level.parts, part)
end

local function add_walkway(level: types.Level, height: number, west: number, east: number, north: number, south: number)
    add_block(level, make_box(west, east, height - WALKWAY_THICKNESS, height, north, south))
end

local function add_chasm(level: types.Level)
    -- The balcony of the lookout, and the walkway to the tall hall.
    add_walkway(level, ENTRANCE, 52, 58, -12, 24)
    add_walkway(level, ENTRANCE, 58, 108, -3, 3)
    -- From the tall hall to the key room.
    add_walkway(level, TOP, 52, 108, 8, 14)
    -- Down from the balcony to the south room.
    for step = 0, 2 do
        local west = 58 + 8 * step
        local high = ENTRANCE - 4 * step
        add_ramp(level, make_box(west, west + 8, high - 4, high, 18, 24), "west")
        add_walkway(level, high - 4, west, west + 8, 18, 24)
    end
    add_walkway(level, MIDDLE, 82, 108, 18, 24)
    -- The balcony of the north room, and a pillar that only a jump leads to.
    add_walkway(level, MIDDLE, 74, 92, -28, -20)
    add_block(level, make_box(60, 68, 0, MIDDLE, -26, -18))
    -- From the low room to the exit, and to a chest below the other walkways.
    add_walkway(level, BOTTOM, 80, 86, -28, 26)
    add_walkway(level, BOTTOM, 86, 108, -17, -11)
    add_walkway(level, BOTTOM, 68, 80, 18, 26)
end

local function add_parts_of_rooms(level: types.Level)
    -- The way up in the tall hall.
    add_ramp(level, make_box(138, 146, ENTRANCE, TOP, -16, 8), "south")
    add_walkway(level, TOP, 110, 146, 8, 14)
    -- The way down to the low room.
    add_ramp(level, make_box(36, 60, BOTTOM, MIDDLE, -42, -36), "east")
    for _, south in { 4, 18 } do
        add_block(level, make_box(126, 128, MIDDLE, 63, south, south + 2))
    end
end

-- Adds a solid object with its middle at a place.
local function add_solid(level: types.Level, kind: string, place: vector, size: vector)
    table.insert(level.objects, {
        kind = kind,
        at = place - cell(size.x // 2, 0, size.z // 2),
        values = { box = size * lattice.CELL_METRES },
    })
end

local function add_lock(level: types.Level)
    local low = get_cell(108, BOTTOM, -17)
    local key = get_cell(28, TOP, 11)
    table.insert(level.objects, {
        kind = "lock",
        at = low,
        values = {
            door_size = cell(1, DOORWAY_HEIGHT, 6) * lattice.CELL_METRES,
            into = cell(1, 0, 0),
            lock = 0,
            key_offset = (key - low) * lattice.CELL_METRES,
        },
    })
    table.insert(level.doors, { from = get_cell(104, BOTTOM, -14), to = get_cell(114, BOTTOM, -14) })
end

-- A walk that takes every walkway and enters every room.
local function make_circuit(): { vector }
    return {
        get_cell(35, ENTRANCE, 0),
        get_cell(55, ENTRANCE, 0),
        get_cell(112, ENTRANCE, 0),
        get_cell(142, ENTRANCE, -20),
        get_cell(142, TOP, 11),
        get_cell(55, TOP, 11),
        get_cell(28, TOP, 11),
        get_cell(36, TOP, -5),
        get_cell(43, TOP, -5),
        get_cell(32, ENTRANCE, -5),
        get_cell(32, ENTRANCE, -36),
        get_cell(118, ENTRANCE, -36),
        get_cell(118, ENTRANCE, 0),
        get_cell(55, ENTRANCE, 0),
        get_cell(55, ENTRANCE, 21),
        get_cell(115, MIDDLE, 21),
        get_cell(115, MIDDLE, -36),
        get_cell(83, MIDDLE, -36),
        get_cell(83, MIDDLE, -24),
        get_cell(83, MIDDLE, -36),
        get_cell(62, MIDDLE, -39),
        get_cell(32, BOTTOM, -39),
        get_cell(32, BOTTOM, -33),
        get_cell(83, BOTTOM, -33),
        get_cell(83, BOTTOM, 22),
        get_cell(83, BOTTOM, -14),
        get_cell(114, BOTTOM, -14),
        get_cell(115, BOTTOM, -6),
        get_cell(120, BOTTOM + 1, -6),
        get_cell(122, BOTTOM + 1, -6),
    }
end

function stacked.generate(request: types.Request): types.Level?
    local level: types.Level = {
        attempt = 0,
        spaces = {},
        parts = {},
        objects = {},
        circuit = make_circuit(),
        room_names = {},
        drops = { { from = get_cell(43, ENTRANCE, -5), to = get_cell(36, TOP, -5) } },
        doors = {},
    }
    for index, room in make_rooms() do
        level.spaces[index] = room.air
        level.room_names[index] = room.name
        for _, place in room.spawners do
            table.insert(level.objects, { kind = "spawner", at = place, values = { makes = "baddie" } })
        end
    end
    local entrance = request.entrance
    table.insert(level.spaces, {
        {
            low = entrance - cell(0, 0, lattice.PASSAGE_HALF_WIDTH),
            size = cell(20, lattice.PASSAGE_HEIGHT, 2 * lattice.PASSAGE_HALF_WIDTH),
        },
    })
    add_chasm(level)
    add_parts_of_rooms(level)
    add_lock(level)
    table.insert(level.objects, {
        kind = "pit",
        at = get_cell(80, 0, 0),
        values = { size = cell(56, PIT_HEIGHT, 56) * lattice.CELL_METRES },
    })
    add_solid(level, "bind_point", get_cell(26, ENTRANCE, 8), BIND_POINT_SIZE)
    for _, place in { get_cell(120, BOTTOM, -18), get_cell(64, MIDDLE, -22), get_cell(71, BOTTOM, 22) } do
        add_solid(level, "chest", place, CHEST_SIZE)
    end
    -- The exit, on its plinth.
    add_block(level, make_box(118, 122, BOTTOM, BOTTOM + 1, -8, -4))
    level.exit = { at = get_cell(120, BOTTOM + 1, -6), side = "east" }
    return level
end

return stacked
