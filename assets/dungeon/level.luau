-- Turns a plan and its layout into the parts of a level, all in cells from the
-- lowest corner of the envelope.

local lattice = require("@game/dungeon/lattice")
local layouts = require("@game/dungeon/layout")
local plans = require("@game/dungeon/plan")
local rooms = require("@game/dungeon/rooms")
local types = require("@dungeon")

type Side = types.Side
type Box = types.Box
type Plan = plans.Plan
type Layout = layouts.Layout
type Design = rooms.Design
type Values = { [string]: boolean | number | string | vector }

local levels = {}

local HALF_WIDTH = lattice.PASSAGE_HALF_WIDTH
local HEIGHT = lattice.PASSAGE_HEIGHT
local RAMP_LENGTH = 2 * lattice.FLOOR_CELLS
local PLINTH_HALF_WIDTH = 2
local PLINTH_HEIGHT = 1
local DOOR_THICKNESS = 1
-- The percentage of keys that a baddie carries.
local CARRIED_KEYS = 30
-- The percentage of ramps between rooms that have a trap.
local TRAPPED_RAMPS = 25
local BIND_POINT_SIZE = vector.create(1, 2.5, 1)
local CHEST_SIZE = vector.create(2, 1.5, 2)

local function get_origin(room: layouts.PlacedRoom): vector
    return room.spot * lattice.SPOT_CELLS
end

local function make_plinth(middle: vector): types.Part
    return {
        shape = "box",
        low = middle - vector.create(PLINTH_HALF_WIDTH, 0, PLINTH_HALF_WIDTH),
        size = vector.create(2 * PLINTH_HALF_WIDTH, PLINTH_HEIGHT, 2 * PLINTH_HALF_WIDTH),
    }
end

local function add_room(level: types.Level, design: Design, origin: vector)
    local air: { Box } = {}
    for index, box in design.air do
        air[index] = { low = origin + box.low, size = box.size }
    end
    table.insert(level.spaces, air)
    for _, part in design.parts do
        local moved = table.clone(part)
        moved.low = origin + part.low
        table.insert(level.parts, moved)
    end
    local gold_path = design.gold_path
    if gold_path then
        table.insert(level.parts, make_plinth(origin + gold_path[#gold_path]))
    end
end

-- A ramp of a passage: the middle of its upper edge, and the side that it goes down to.
type Ramp = { top: vector, down: Side }

-- Adds the air of a straight passage, and the ramp in its middle if the floors
-- differ, which it returns. A drop stays on the upper floor.
local function add_straight(level: types.Level, a: vector, b: vector, is_drop: boolean, air: { Box }): Ramp?
    local goes_east = a.z == b.z
    local near, far = a, b
    if a.x > b.x or a.z > b.z then
        near, far = b, a
    end
    local first = if goes_east then near.x else near.z
    local last = if goes_east then far.x else far.z
    local function make_section(from: number, to: number, low: number, high: number): Box
        return if goes_east
            then {
                low = vector.create(from, low, near.z - HALF_WIDTH),
                size = vector.create(to - from, high - low, 2 * HALF_WIDTH),
            }
            else {
                low = vector.create(near.x - HALF_WIDTH, low, from),
                size = vector.create(2 * HALF_WIDTH, high - low, to - from),
            }
    end
    local low, high = math.min(near.y, far.y), math.max(near.y, far.y)
    if is_drop or low == high then
        table.insert(air, make_section(first, last, high, high + HEIGHT))
        return nil
    end
    local ramp_first = first + (last - first - RAMP_LENGTH) // 2
    local ramp_last = ramp_first + RAMP_LENGTH
    if ramp_first > first then
        table.insert(air, make_section(first, ramp_first, near.y, near.y + HEIGHT))
    end
    table.insert(air, make_section(ramp_first, ramp_last, low, high + HEIGHT))
    if last > ramp_last then
        table.insert(air, make_section(ramp_last, last, far.y, far.y + HEIGHT))
    end
    local rising: Side = if goes_east then "east" else "south"
    local ramp = make_section(ramp_first, ramp_last, low, high)
    local part: types.Part = {
        shape = "ramp",
        low = ramp.low,
        size = ramp.size,
        high_side = if far.y > near.y then rising else lattice.OPPOSITES[rising],
    }
    table.insert(level.parts, part)
    local top = if far.y > near.y then ramp_last else ramp_first
    return {
        top = if goes_east then vector.create(top, high, near.z) else vector.create(near.x, high, top),
        down = if far.y > near.y then lattice.OPPOSITES[rising] else rising,
    }
end

-- Returns the middle of the side of a bend that faces `other`.
local function get_bend_edge(center: vector, other: vector): vector
    local way = vector.sign(other - center)
    return center + vector.create(way.x, 0, way.z) * HALF_WIDTH
end

-- A placed doorway: the middle of its bottom edge, and the cells from just
-- inside it to the hub of its room.
type PlacedDoorway = { sill: vector, side: Side, path: { vector } }

local function get_doorway(layout: Layout, room: number, index: number): PlacedDoorway
    local placed = layout.rooms[room]
    local origin = get_origin(placed)
    local doorway = placed.design.doorways[index]
    local path = {}
    for at, cell in doorway.path do
        path[at] = origin + cell
    end
    return { sill = origin + doorway.sill, side = doorway.side, path = path }
end

-- A passage from the inside of its first room to the inside of its second.
type PlacedPassage = { from: PlacedDoorway, to: PlacedDoorway, bends: { vector } }

local function get_passages(plan: Plan, layout: Layout): { PlacedPassage }
    local placed: { PlacedPassage } = {}
    for index, passage in plan.passages do
        local route = layout.routes[index]
        local bends = {}
        for at, bend in route.bends do
            bends[at] = lattice.get_center(bend)
        end
        placed[index] = {
            from = get_doorway(layout, passage.from, route.from_doorway),
            to = get_doorway(layout, passage.to, route.to_doorway),
            bends = bends,
        }
    end
    return placed
end

-- Adds its ramps to `ramps`.
local function add_passage(level: types.Level, passage: PlacedPassage, is_drop: boolean, ramps: { Ramp })
    local air: { Box } = {}
    local from = passage.from.sill
    for index, center in passage.bends do
        local ramp = add_straight(level, from, get_bend_edge(center, from), false, air)
        if ramp then
            table.insert(ramps, ramp)
        end
        table.insert(air, {
            low = center - vector.create(HALF_WIDTH, 0, HALF_WIDTH),
            size = vector.create(2 * HALF_WIDTH, HEIGHT, 2 * HALF_WIDTH),
        })
        from = get_bend_edge(center, passage.bends[index + 1] or passage.to.sill)
    end
    local last = add_straight(level, from, passage.to.sill, is_drop, air)
    if last then
        table.insert(ramps, last)
    end
    table.insert(level.spaces, air)
end

-- In radians, from east to the left.
local YAWS: { [Side]: number } = { east = 0, north = math.pi / 2, west = math.pi, south = -math.pi / 2 }

local function add_traps(level: types.Level, ramps: { Ramp }, chance: types.Chance)
    local size = vector.create(RAMP_LENGTH, lattice.FLOOR_CELLS, 2 * HALF_WIDTH)
    for _, ramp in ramps do
        if chance:choose_below(100) < TRAPPED_RAMPS then
            table.insert(level.objects, {
                kind = "boulder_trap",
                at = ramp.top,
                values = { ramp = size * lattice.CELL_METRES } :: Values,
                angles = { yaw = YAWS[ramp.down] },
            })
        end
    end
end

-- Gives each key in a room its own place.
local function get_key_cells(plan: Plan, layout: Layout): { vector }
    local cells = {}
    local used = table.create(plan.room_count, 0)
    for key, room in plan.keys do
        used[room] += 1
        cells[key] = get_origin(layout.rooms[room]) + layout.rooms[room].design.keys[used[room]]
    end
    return cells
end

-- Adds each door with its key. The door is just outside the room of its doorway,
-- where the passage is always level.
local function add_locks(
    level: types.Level,
    plan: Plan,
    passages: { PlacedPassage },
    key_cells: { vector },
    chance: types.Chance
)
    local function add_lock(doorway: PlacedDoorway, key: number?)
        local direction = lattice.DIRECTIONS[doorway.side]
        local across = vector.create(direction.z, 0, direction.x) * HALF_WIDTH
        local a = doorway.sill + across
        local b = doorway.sill - across + direction * DOOR_THICKNESS
        local low = vector.min(a, b)
        local size = vector.max(a, b) - low + vector.create(0, HEIGHT, 0)
        -- Locks are numbered from 0 in the world, and barred doors have no number.
        local lock = if key then key - 1 else nil
        table.insert(level.objects, {
            kind = "lock",
            at = low,
            values = { door_size = size * lattice.CELL_METRES, into = direction, lock = lock } :: Values,
        })
        if key then
            local at = key_cells[key]
            table.insert(level.objects, {
                kind = "key_place",
                at = at,
                values = {
                    lock = lock,
                    door_offset = (low - at) * lattice.CELL_METRES,
                    -- No baddie waits in the first room.
                    is_carried = plan.keys[key] ~= plans.START and chance:choose_below(100) < CARRIED_KEYS,
                } :: Values,
            })
        end
    end
    for index, passage in plan.passages do
        if passage.lock then
            add_lock(passages[index].from, passage.lock)
        elseif passage.is_barred then
            add_lock(passages[index].to)
        end
    end
end

-- Adds at least one in every room but the start.
local function add_spawners(level: types.Level, layout: Layout, chance: types.Chance)
    for index = plans.START + 1, #layout.rooms do
        local room = layout.rooms[index]
        local places = room.design.spawners
        for place = 1, 1 + chance:choose_below(#places) do
            table.insert(level.objects, {
                kind = "spawner",
                at = get_origin(room) + places[place],
                values = { makes = "baddie" },
            })
        end
    end
end

-- Adds a solid object to a room. Its size is in cells.
local function add_solid(level: types.Level, kind: string, room: layouts.PlacedRoom, cell: vector, size: vector)
    table.insert(level.objects, {
        kind = kind,
        at = get_origin(room) + cell - vector.create(size.x // 2, 0, size.z // 2),
        values = { size = size * lattice.CELL_METRES },
    })
end

local function add_chests_and_bind_points(level: types.Level, plan: Plan, layout: Layout)
    for _, index in plan.chests do
        local room = layout.rooms[index]
        add_solid(level, "chest", room, room.design.chest or room.design.keys[1], CHEST_SIZE)
    end
    for _, index in plan.bind_points do
        local room = layout.rooms[index]
        add_solid(level, "bind_point", room, room.design.keys[1], BIND_POINT_SIZE)
    end
end

-- Adds the exit on its plinth, and the way to it from the hub. Returns the way
-- through it.
local function add_exit(level: types.Level, design: Design, origin: vector): vector
    local gold_path = design.gold_path
    if gold_path == nil then
        return vector.zero
    end
    local before = design.hub
    for index = 1, #gold_path - 1 do
        before = gold_path[index]
        table.insert(level.circuit, origin + before)
    end
    local top = gold_path[#gold_path] + vector.create(0, PLINTH_HEIGHT, 0)
    local way = top - before
    local faces_east = math.abs(way.x) >= math.abs(way.z)
    level.exit = { at = origin + top, side = if faces_east then "east" else "south" }
    table.insert(level.circuit, origin + top)
    return if faces_east
        then vector.create(if way.x < 0 then -1 else 1, 0, 0)
        else vector.create(0, 0, if way.z < 0 then -1 else 1)
end

-- Adds a walk that goes in, through every passage, and out of the exit.
local function add_circuit(
    level: types.Level,
    plan: Plan,
    layout: Layout,
    passages: { PlacedPassage },
    key_cells: { vector }
)
    local circuit = level.circuit
    local taken_keys: { [number]: boolean } = {}
    local function take_keys(room: number)
        for key, key_room in plan.keys do
            if key_room == room and not taken_keys[key] then
                taken_keys[key] = true
                table.insert(circuit, key_cells[key])
                table.insert(circuit, get_origin(layout.rooms[room]) + layout.rooms[room].design.hub)
            end
        end
    end
    local function go_out(doorway: PlacedDoorway)
        for index = #doorway.path - 1, 1, -1 do
            table.insert(circuit, doorway.path[index])
        end
    end
    local function go_in(doorway: PlacedDoorway)
        for _, cell in doorway.path do
            table.insert(circuit, cell)
        end
    end
    go_in(get_doorway(layout, plans.START, layout.entrance_doorway))
    take_keys(plans.START)
    for _, step in plans.find_tour(plan) do
        local passage = passages[math.abs(step)]
        if step > 0 then
            go_out(passage.from)
            for _, bend in passage.bends do
                table.insert(circuit, bend)
            end
            go_in(passage.to)
        else
            go_out(passage.to)
            for index = #passage.bends, 1, -1 do
                table.insert(circuit, passage.bends[index])
            end
            go_in(passage.from)
        end
        take_keys(plans.get_room_after(plan, step))
    end
    local goal = layout.rooms[plans.GOAL]
    local through = add_exit(level, goal.design, get_origin(goal))
    table.insert(circuit, circuit[#circuit] + through * PLINTH_HALF_WIDTH)
end

-- Adds the places to stand above and below each drop, and on both sides of
-- each door.
local function add_barriers(level: types.Level, plan: Plan, passages: { PlacedPassage })
    for index, passage in plan.passages do
        local placed = passages[index]
        local cells = table.clone(placed.bends)
        table.insert(cells, 1, placed.from.path[1])
        table.insert(cells, placed.to.path[1])
        if passage.is_drop then
            table.insert(level.drops, { from = cells[#cells], to = cells[#cells - 1] })
        elseif passage.lock then
            table.insert(level.doors, { from = cells[1], to = cells[2] })
        elseif passage.is_barred then
            table.insert(level.doors, { from = cells[#cells], to = cells[#cells - 1] })
        end
    end
end

local function make_empty(): types.Level
    return {
        spaces = {},
        parts = {},
        objects = {},
        circuit = {},
        room_names = {},
        drops = {},
        doors = {},
    }
end

-- `entrance` is the cell in the middle of the bottom edge of the entrance.
function levels.make(
    plan: Plan,
    layout: Layout,
    entrance: vector,
    chance: types.Chance
): types.Level
    local level = make_empty()
    for index = 1, plan.room_count do
        local room = layout.rooms[index]
        add_room(level, room.design, get_origin(room))
        level.room_names[index] = room.design.name
    end
    local passages = get_passages(plan, layout)
    local ramps: { Ramp } = {}
    for index, passage in passages do
        add_passage(level, passage, plan.passages[index].is_drop, ramps)
    end
    local way_in: { Box } = {}
    local first = get_doorway(layout, plans.START, layout.entrance_doorway)
    add_straight(level, entrance, first.sill, false, way_in)
    table.insert(level.spaces, way_in)

    local key_cells = get_key_cells(plan, layout)
    add_locks(level, plan, passages, key_cells, chance)
    add_spawners(level, layout, chance)
    add_chests_and_bind_points(level, plan, layout)
    add_circuit(level, plan, layout, passages, key_cells)
    add_barriers(level, plan, passages)
    -- Last, so that the rest of a dungeon does not depend on its traps.
    add_traps(level, ramps, chance)
    return level
end

-- Makes a level of a single room, with a walk along all its paths.
function levels.make_sample(design: Design): types.Level
    local level = make_empty()
    add_room(level, design, vector.zero)
    level.room_names = { design.name }
    local circuit = level.circuit
    table.insert(circuit, design.hub)
    for _, doorway in design.doorways do
        for index = #doorway.path - 1, 1, -1 do
            table.insert(circuit, doorway.path[index])
        end
        for index = 2, #doorway.path do
            table.insert(circuit, doorway.path[index])
        end
    end
    for _, key in design.keys do
        table.insert(circuit, key)
        table.insert(circuit, design.hub)
    end
    add_exit(level, design, vector.zero)
    return level
end

return levels
