-- The rooms that dungeons are built from, designed by hand. Positions are in
-- cells from the north-west corner of the lowest floor. docs/dungeons.md
-- explains the parts of a design.

local lattice = require("@game/dungeon/lattice")
local types = require("@dungeon")

type Side = types.Side
type Box = types.Box
type Part = types.Part

export type Doorway = {
    -- The middle of the bottom edge.
    sill: vector,
    side: Side,
    -- A drop may come in one floor above this doorway.
    takes_drop: boolean,
    -- The cells from just inside it to the hub.
    path: { vector },
}

export type Design = {
    name: string,
    -- In columns and floors.
    size: vector,
    -- Must not overlap.
    air: { Box },
    parts: { Part },
    doorways: { Doorway },
    -- A place to stand that every path leads to.
    hub: vector,
    keys: { vector },
    -- Used from the first on. A room may use only some of them.
    spawners: { vector },
    -- Only for goal rooms: from the hub to the foot of the plinth.
    gold_path: { vector }?,
    -- The place of its chest. Without it, a chest goes where the first key would.
    chest: vector?,
    can_be_start: boolean,
}

local rooms = {}

local COLUMN = lattice.COLUMN_CELLS
local MIDDLE = COLUMN / 2

local cell = vector.create

local function make_box(low: vector, high: vector): Box
    return { low = low, size = high - low }
end

local function make_block(low: vector, high: vector): Part
    return { shape = "box", low = low, size = high - low }
end

local function make_ramp(low: vector, high: vector, high_side: Side): Part
    return { shape = "ramp", low = low, size = high - low, high_side = high_side }
end

-- Makes a square room in the middle of its block.
local function make_box_room(name: string, half_width: number, height: number): Design
    local hub = cell(MIDDLE, 0, MIDDLE)
    local corner = cell(half_width, 0, half_width)
    local doorways: { Doorway } = {}
    for _, side in lattice.SIDES do
        local direction = lattice.DIRECTIONS[side]
        local sill = hub + direction * half_width
        table.insert(doorways, {
            sill = sill,
            side = side,
            takes_drop = false,
            path = { sill - direction * 2, hub },
        })
    end
    local key = half_width - 3
    return {
        name = name,
        size = cell(1, math.ceil(height / lattice.FLOOR_CELLS), 1),
        air = { make_box(hub - corner, hub + corner + cell(0, height, 0)) },
        parts = {},
        doorways = doorways,
        hub = hub,
        keys = { hub + cell(key, 0, key), hub + cell(-key, 0, key), hub + cell(-key, 0, -key) },
        spawners = { hub + cell(-4, 0, 4), hub + cell(4, 0, -4) },
        can_be_start = true,
    }
end

local function make_plain_room(): Design
    return make_box_room("plain", 9, 10)
end

local function make_closet(): Design
    local design = make_box_room("closet", 6, 10)
    design.spawners = { design.hub }
    return design
end

-- Passages can drop into this one on any side.
local function make_hall(): Design
    local design = make_box_room("hall", 10, 19)
    for _, doorway in design.doorways do
        doorway.takes_drop = true
    end
    for _, x in { 12, 26 } do
        for _, z in { 12, 26 } do
            table.insert(design.parts, make_block(cell(x, 0, z), cell(x + 2, 19, z + 2)))
        end
    end
    design.keys = { cell(23, 0, 23), cell(17, 0, 23), cell(17, 0, 17) }
    design.spawners = { cell(16, 0, 20), cell(24, 0, 20), cell(20, 0, 25) }
    return design
end

local function make_dais(): Design
    local design = make_box_room("dais", 9, 10)
    table.remove(design.doorways, 1)
    design.keys = {}
    design.gold_path = { cell(26, 0, 20) }
    design.chest = cell(26, 0, 15)
    design.can_be_start = false
    return design
end

-- A pit with stepping stones across it. Players who fall in can walk out up
-- the ramps.
local function make_pit(): Design
    local hub = cell(61, 8, 20)
    local function make_path(...: vector): { vector }
        local path = { ... }
        for _, x in { 24, 32, 40, 48, 56 } do
            table.insert(path, cell(x, if x == 40 then 10 else 8, 20))
        end
        table.insert(path, hub)
        return path
    end
    return {
        name = "pit",
        size = cell(2, 3, 1),
        air = {
            make_box(cell(11, 8, 10), cell(26, 20, 30)),
            make_box(cell(26, 0, 10), cell(54, 20, 30)),
            make_box(cell(54, 8, 10), cell(69, 20, 30)),
        },
        parts = {
            make_block(cell(30, 0, 18), cell(34, 8, 22)),
            make_block(cell(38, 0, 18), cell(42, 10, 22)),
            make_block(cell(46, 0, 18), cell(50, 8, 22)),
            make_ramp(cell(26, 0, 10), cell(42, 8, 14), "west"),
            make_ramp(cell(38, 0, 26), cell(54, 8, 30), "east"),
        },
        doorways = {
            { sill = cell(69, 8, 20), side = "east", takes_drop = false, path = { cell(67, 8, 20), hub } },
            { sill = cell(60, 8, 30), side = "south", takes_drop = false, path = { cell(60, 8, 28), hub } },
            { sill = cell(11, 8, 20), side = "west", takes_drop = false, path = make_path(cell(13, 8, 20)) },
            {
                sill = cell(20, 8, 10),
                side = "north",
                takes_drop = false,
                path = make_path(cell(20, 8, 12), cell(20, 8, 20)),
            },
        },
        hub = hub,
        keys = { cell(65, 8, 26), cell(65, 8, 14), cell(57, 8, 14) },
        spawners = { cell(61, 8, 17), cell(18, 8, 24) },
        can_be_start = false,
    }
end

-- Three pillars, each higher than the last, with the goal on top and a chest on a
-- ledge beside it.
local function make_pillars(): Design
    local hub = cell(16, 0, 20)
    return {
        name = "pillars",
        size = cell(1, 2, 1),
        air = { make_box(cell(9, 0, 9), cell(31, 14, 31)) },
        parts = {
            make_block(cell(24, 0, 25), cell(28, 2, 29)),
            make_block(cell(24, 0, 18), cell(28, 4, 22)),
            make_block(cell(24, 0, 11), cell(31, 5, 15)),
        },
        doorways = {
            { sill = cell(20, 0, 31), side = "south", takes_drop = false, path = { cell(20, 0, 29), hub } },
            { sill = cell(9, 0, 20), side = "west", takes_drop = false, path = { cell(11, 0, 20), hub } },
            { sill = cell(20, 0, 9), side = "north", takes_drop = false, path = { cell(20, 0, 11), hub } },
        },
        hub = hub,
        keys = {},
        spawners = { cell(14, 0, 16), cell(14, 0, 25) },
        gold_path = { cell(20, 0, 27), cell(26, 2, 27), cell(26, 4, 20), cell(26, 5, 13) },
        chest = cell(30, 5, 13),
        can_be_start = false,
    }
end

-- Two steps that must be jumped, up to a doorway on the next floor.
local function make_steps(): Design
    local hub = cell(14, 0, 20)
    return {
        name = "steps",
        size = cell(1, 3, 1),
        air = { make_box(cell(11, 0, 12), cell(29, 20, 28)) },
        parts = {
            make_block(cell(17, 0, 12), cell(21, 4, 28)),
            make_block(cell(21, 0, 12), cell(29, 8, 28)),
        },
        doorways = {
            {
                sill = cell(29, 8, 20),
                side = "east",
                takes_drop = false,
                path = { cell(27, 8, 20), cell(19, 4, 20), hub },
            },
            { sill = cell(11, 0, 20), side = "west", takes_drop = false, path = { cell(13, 0, 20), hub } },
        },
        hub = hub,
        keys = { cell(14, 0, 25), cell(14, 0, 15), cell(13, 0, 23) },
        spawners = { hub },
        can_be_start = false,
    }
end

-- A long, straight room with doorways at both ends and along both sides.
local function make_gallery(): Design
    local hub = cell(40, 0, 20)
    local doorways: { Doorway } = {
        { sill = cell(71, 0, 20), side = "east", takes_drop = false, path = { cell(69, 0, 20), hub } },
        { sill = cell(9, 0, 20), side = "west", takes_drop = false, path = { cell(11, 0, 20), hub } },
    }
    for _, x in { 20, 60 } do
        for _, side in { "south", "north" } :: { Side } do
            local out = lattice.DIRECTIONS[side]
            local beside = cell(x, 0, 20)
            table.insert(doorways, {
                sill = beside + out * 6,
                side = side,
                takes_drop = false,
                path = { beside + out * 4, beside, hub },
            })
        end
    end
    local parts = {}
    for _, x in { 28, 50 } do
        table.insert(parts, make_block(cell(x, 0, 14), cell(x + 2, 10, 16)))
        table.insert(parts, make_block(cell(x, 0, 24), cell(x + 2, 10, 26)))
    end
    return {
        name = "gallery",
        size = cell(2, 2, 1),
        air = { make_box(cell(9, 0, 14), cell(71, 10, 26)) },
        parts = parts,
        doorways = doorways,
        hub = hub,
        keys = { cell(40, 0, 24), cell(36, 0, 16), cell(44, 0, 16) },
        spawners = { cell(28, 0, 20), cell(52, 0, 20), cell(36, 0, 23) },
        can_be_start = false,
    }
end

local NEXT_SIDES: { [Side]: Side } = { east = "south", south = "west", west = "north", north = "east" }

-- Rotates a design from east to south.
function rooms.rotate(design: Design): Design
    local depth = design.size.z * COLUMN
    local function rotate(at: vector): vector
        return cell(depth - at.z, at.y, at.x)
    end
    local function rotate_all(cells: { vector }): { vector }
        local rotated = {}
        for index, at in cells do
            rotated[index] = rotate(at)
        end
        return rotated
    end
    local function rotate_box(box: Box): Box
        local size = box.size
        return { low = rotate(box.low + cell(0, 0, size.z)), size = cell(size.z, size.y, size.x) }
    end
    local rotated = table.clone(design)
    rotated.size = cell(design.size.z, design.size.y, design.size.x)
    rotated.air = {}
    for index, box in design.air do
        rotated.air[index] = rotate_box(box)
    end
    rotated.parts = {}
    for index, part in design.parts do
        local box = rotate_box(part)
        rotated.parts[index] = {
            shape = part.shape,
            low = box.low,
            size = box.size,
            high_side = if part.high_side then NEXT_SIDES[part.high_side] else nil,
        }
    end
    rotated.doorways = {}
    for index, doorway in design.doorways do
        rotated.doorways[index] = {
            sill = rotate(doorway.sill),
            side = NEXT_SIDES[doorway.side],
            takes_drop = doorway.takes_drop,
            path = rotate_all(doorway.path),
        }
    end
    rotated.hub = rotate(design.hub)
    rotated.keys = rotate_all(design.keys)
    rotated.spawners = rotate_all(design.spawners)
    rotated.chest = if design.chest then rotate(design.chest) else nil
    rotated.gold_path = if design.gold_path then rotate_all(design.gold_path) else nil
    return rotated
end

local function make_rotations(design: Design): { Design }
    local rotations = { design }
    for quarter = 2, 4 do
        rotations[quarter] = rooms.rotate(rotations[quarter - 1])
    end
    return rotations
end

-- Each design with its four rotations. The common ones are for any plan, and the
-- others only for plans that name them.
local COMMON_DESIGNS: { { Design } } = {
    make_rotations(make_plain_room()),
    make_rotations(make_closet()),
    make_rotations(make_hall()),
    make_rotations(make_dais()),
    make_rotations(make_pit()),
    make_rotations(make_pillars()),
    make_rotations(make_steps()),
}
rooms.COMMON_DESIGNS = COMMON_DESIGNS

local DESIGNS = table.clone(COMMON_DESIGNS)
table.insert(DESIGNS, make_rotations(make_gallery()))
rooms.DESIGNS = DESIGNS

return rooms
