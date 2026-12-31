-- The stands of the test ground (assets/kinds/test_ground.luau): one for each thing to try,
-- with a sign. To add one, add it to the list at the end. They stand along both sides of a
-- street that goes east. Everything about a stand is measured from its own middle, as if one
-- walked up to it going east.

local grounds = require("@dungeon")

type Angles = grounds.Angles

-- An object of a stand, in metres.
export type Object = {
    kind: string,
    at: vector,
    angles: Angles?,
    values: { [string]: any },
    -- Only for portals: where it leads. Without it, that is the start of the street.
    leads_to: { at: vector, angles: Angles }?,
}

export type Stand = {
    name: string,
    -- In cells. A ramp rises along the way that one walks up to the stand.
    parts: { { shape: "box" | "ramp", low: vector, size: vector } }?,
    holes: { grounds.Box }?,
    objects: { Object },
}

export type Placed = {
    stand: Stand,
    -- In cells from the corner of the ground.
    at: vector,
    -- The side of the street that it is on, which gives the way to walk up to it.
    side: "north" | "south",
}

local stands = {}

-- All in cells.
stands.LENGTH = 200
stands.WIDTH = 100
local STREET = stands.WIDTH / 2
-- From the middle of the street to that of a stand.
local AWAY = 20
local FIRST, APART = 36, 18
stands.START = vector.create(10, 0, STREET)
-- The portals lead here, a little above the ground.
stands.ARRIVAL = vector.create(20, 0.8, STREET)
stands.RESET = vector.create(14, 0, STREET - 8)

-- In metres.
local PORTAL_MIDDLE = 1.5
local QUARTER = math.pi / 2

-- A portal with the middle of its opening at a height in metres.
local function make_portal(height: number, pitch: number, roll: number): Object
    local angles: Angles = { yaw = 0, pitch = math.rad(pitch), roll = math.rad(roll) }
    return { kind = "portal", at = vector.create(0, height, 0), angles = angles, values = {} }
end

local function make_doorway(name: string, pitch: number, roll: number): Stand
    return { name = name, objects = { make_portal(PORTAL_MIDDLE, pitch, roll) } }
end

local PIT = { low = vector.create(-3, -3, -2), size = vector.create(6, 3, 4) }

local function make_hole(name: string, leads_to: { at: vector, angles: Angles }?): Stand
    local portal = make_portal(-0.1, -90, 0)
    portal.leads_to = leads_to
    return { name = name, holes = { PIT }, objects = { portal } }
end

-- A wall with a door in it. `lock` is the number of its key, or nil for a barred door.
local function make_door(name: string, lock: number?): Stand
    local corner = vector.create(0, 0, -1)
    local objects: { Object } = {
        {
            kind = "lock",
            at = corner,
            values = { door_size = vector.create(0.5, 3, 2), into = vector.create(1, 0, 0), lock = lock },
        },
    }
    if lock then
        local key = vector.create(-3, 0, 2)
        table.insert(objects, { kind = "key_place", at = key, values = { lock = lock, door_offset = corner - key } })
    end
    return {
        name = name,
        parts = {
            { shape = "box", low = vector.create(0, 0, -7), size = vector.create(1, 6, 5) },
            { shape = "box", low = vector.create(0, 0, 2), size = vector.create(1, 6, 5) },
        },
        objects = objects,
    }
end

-- As long, high and wide as the ramps of dungeons, with some floor above it.
local TRAP: Stand = {
    name = "Ramp with a boulder trap",
    parts = {
        { shape = "ramp", low = vector.create(-10, 0, -3), size = vector.create(16, 8, 6) },
        { shape = "box", low = vector.create(6, 0, -3), size = vector.create(6, 8, 6) },
    },
    objects = {
        {
            kind = "boulder_trap",
            at = vector.create(3, 4, 0),
            angles = { yaw = math.pi },
            values = { ramp = vector.create(8, 4, 3) },
        },
    },
}

-- Its walls hide the baddie from the street. One gets in from the back.
local PEN: Stand = {
    name = "Baddie (go in from the back)",
    parts = {
        { shape = "box", low = vector.create(-8, 0, -8), size = vector.create(1, 6, 16) },
        { shape = "box", low = vector.create(-7, 0, -8), size = vector.create(15, 6, 1) },
        { shape = "box", low = vector.create(-7, 0, 7), size = vector.create(15, 6, 1) },
    },
    objects = { { kind = "spawner", at = vector.zero, values = { makes = "baddie" } } },
}

local CHEST: Stand = {
    name = "Chest",
    objects = { { kind = "chest", at = vector.create(0, 0, -0.5), values = { size = vector.create(1, 0.75, 1) } } },
}

local BIND_POINT: Stand = {
    name = "Bind point",
    objects = {
        { kind = "bind_point", at = vector.create(0, 0, -0.25), values = { size = vector.create(0.5, 1.25, 0.5) } },
    },
}

local NORTH: { Stand } = {
    make_doorway("Upright doorway", 0, 0),
    make_doorway("Leans towards you", 35, 0),
    make_doorway("Leans away from you", -35, 0),
    make_doorway("Rolled by 45 degrees", 0, 45),
    make_doorway("On its side", 0, 90),
    make_doorway("Upside down", 0, 180),
    make_doorway("Leaning and rolled", 25, 60),
    { name = "Overhead: jump into it", objects = { make_portal(2.8, 90, 0) } },
}

local SOUTH: { Stand } = {
    make_hole("Hole in the floor"),
    -- Out of the ground beside it, feet first.
    make_hole("Hole that leads up out of the ground", {
        at = vector.create(-5, 0.1, 0),
        angles = { yaw = 0, pitch = QUARTER },
    }),
    TRAP,
    make_door("Locked door and its key", 1),
    make_door("Barred door, opens from behind"),
    CHEST,
    BIND_POINT,
    PEN,
}

local function add_side(list: { Stand }, side: "north" | "south", placed: { Placed })
    for index, stand in list do
        local z = if side == "north" then STREET - AWAY else STREET + AWAY
        table.insert(placed, { stand = stand, at = vector.create(FIRST + (index - 1) * APART, 0, z), side = side })
    end
end

local PLACED: { Placed } = {}
add_side(NORTH, "north", PLACED)
add_side(SOUTH, "south", PLACED)
stands.PLACED = PLACED

-- Returns the yaw of whoever walks up to a stand.
function stands.get_yaw(placed: Placed): number
    return if placed.side == "north" then QUARTER else -QUARTER
end

-- Converts an offset from a stand's own directions to the ground's.
function stands.rotate(placed: Placed, at: vector): vector
    return if placed.side == "north" then vector.create(at.z, at.y, -at.x) else vector.create(-at.z, at.y, at.x)
end

return stands
