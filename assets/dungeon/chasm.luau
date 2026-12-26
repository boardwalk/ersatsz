-- A dungeon around a chasm: one large space with an endless pit, which the way
-- through crosses on several storeys. docs/stacked-dungeons.md has the idea.

local grid = require("./chasm_grid")
local lattice = require("./lattice")
local locks = require("./locks")
local plans = require("./chasm_plan")
local rects = require("./rects")
local rooms = require("./chasm_rooms")
local types = require("@dungeon")
local walkways = require("./chasm_walkways")

type Chance = types.Chance
type Plan = plans.Plan

local chasm = { SHAPE = grid.SHAPE }

local MAX_ATTEMPTS = 4000
local PIT_HEIGHT = 8
local EYES = vector.create(0, 3, 0)
local CHEST_SIZE = vector.create(2, 1.5, 2)
local BIND_POINT_SIZE = vector.create(1, 2.5, 1)
local MAX_SPAWNERS_IN_CHASM = 7

-- Adds a solid object with its middle at a place.
local function add_solid(level: types.Level, kind: string, place: vector, size: vector)
    table.insert(level.objects, {
        kind = kind,
        at = place - vector.create(size.x // 2, 0, size.z // 2),
        values = { box = size * lattice.CELL_METRES },
    })
end

local function add_spawner(level: types.Level, place: vector)
    table.insert(level.objects, { kind = "spawner", at = place, values = { makes = "baddie" } })
end

-- Returns true if the goal's door can be seen from the edge of the first room.
local function can_see_goal(plan: Plan, parts: { types.Part }): boolean
    local door = plan.goal_door
    local direction = lattice.DIRECTIONS[door.side]
    local to = grid.get_middle(door.place) + direction * (grid.HALF + 2) + EYES
    for _, place in plan.rooms[plans.START].floors do
        for _, side in lattice.SIDES do
            local from = grid.get_middle(place) + lattice.DIRECTIONS[side] * (grid.HALF + 2) + EYES
            if plans.is_chasm(plan, grid.get_place(from)) and walkways.can_see(plan, parts, from, to) then
                return true
            end
        end
    end
    return false
end

local function add_lock(level: types.Level, plan: Plan)
    local door = plan.goal_door
    local doorway = rooms.make_doorway(door)
    local out = lattice.DIRECTIONS[door.side]
    -- The door fills the half of the doorway that is nearer to the chasm.
    local low = doorway.low + vector.max(out, vector.zero)
    local size = doorway.size - vector.abs(out)
    local keys = {}
    for index, key in plan.keys do
        keys[index] = { at = grid.get_middle(key.place), is_carried = key.is_carried }
    end
    locks.add(level, { low = low, size = size }, -out, 0, keys)
    local inside = grid.get_middle(door.place)
    table.insert(level.doors, { from = inside + out * (2 * grid.HALF), to = inside })
end

-- Returns true if there is a floor above a walkway, close by but not right over it.
local function is_overlooked(plan: Plan, place: vector): boolean
    for x = -2, 2 do
        for z = -2, 2 do
            local index = grid.get_index(place + vector.create(x, 1, z))
            local is_floor = plan.has_floor[index] == true or plan.tile_at[index] ~= nil
            if is_floor and (x ~= 0 or z ~= 0) then
                return true
            end
        end
    end
    return false
end

local function has_key_at(plan: Plan, place: vector): boolean
    for _, key in plan.keys do
        if key.place == place then
            return true
        end
    end
    return false
end

local function add_spawners(level: types.Level, plan: Plan, chance: Chance)
    for number, room in plan.rooms do
        if number == plans.START then
            continue
        end
        local free = {}
        for _, place in room.floors do
            local is_exit = number == plans.GOAL and place == room.floors[#room.floors]
            if not has_key_at(plan, place) and not is_exit then
                table.insert(free, grid.get_middle(place))
            end
        end
        if #free == 0 then
            table.insert(free, grid.get_middle(room.floors[1]) + vector.create(2, 0, 0))
        end
        for _ = 1, math.min(1 + chance:choose_below(2) + #free // 4, #free) do
            local index = 1 + chance:choose_below(#free)
            add_spawner(level, free[index])
            table.remove(free, index)
        end
    end
    -- On walkways, first those that a player can shoot down on.
    local free, hidden = {}, {}
    for _, tile in plan.tiles do
        local away = tile.place - grid.ENTRANCE
        if not tile.is_broken and vector.dot(vector.abs(away), vector.one) >= 4 then
            table.insert(if is_overlooked(plan, tile.place) then free else hidden, tile.place)
        end
    end
    for _ = 1, math.clamp((#free + #hidden) // 3, 2, MAX_SPAWNERS_IN_CHASM) do
        local list = if #free > 0 then free else hidden
        if #list > 0 then
            local index = 1 + chance:choose_below(#list)
            add_spawner(level, grid.get_middle(list[index]))
            table.remove(list, index)
        end
    end
end

-- Puts one in the goal, one on the pillar, and one or two in other rooms, first in
-- those with a single door.
local function add_chests(level: types.Level, plan: Plan, chance: Chance, corners: { vector })
    add_solid(level, "chest", corners[plans.GOAL], CHEST_SIZE)
    local top = walkways.get_pillar_top(plan)
    if top then
        add_solid(level, "chest", top, CHEST_SIZE)
    end
    local doors = table.create(#plan.rooms, 0)
    for _, door in plan.doors do
        doors[plan.owners[grid.get_index(door.place)]] += 1
    end
    local wanted = 1 + chance:choose_below(2)
    for most_doors = 1, 4 do
        for number = plans.GOAL + 1, #plan.rooms do
            local is_key_room = plans.has_key(plan, number)
            local has_count = doors[number] == most_doors
            if wanted > 0 and has_count and not is_key_room and corners[number] then
                wanted -= 1
                add_solid(level, "chest", corners[number], CHEST_SIZE)
            end
        end
    end
end

-- Adds a walk that goes into every room, takes the key, and ends at the exit.
local function add_circuit(level: types.Level, plan: Plan)
    local at = grid.ENTRANCE
    local circuit = level.circuit
    table.insert(circuit, grid.get_middle(at))
    local function go_to(place: vector)
        for _, edge in plans.find_way(plan, at, place) do
            for _, point in edge.via do
                table.insert(circuit, point)
            end
            table.insert(circuit, grid.get_middle(edge.to))
        end
        at = place
    end
    for number, room in plan.rooms do
        if number ~= plans.GOAL then
            go_to(room.floors[#room.floors])
        end
    end
    for _, key in plan.keys do
        go_to(key.place)
    end
    local goal = plan.rooms[plans.GOAL]
    local last = goal.floors[#goal.floors]
    go_to(last)
    -- The exit stands on a plinth, in the middle of the last place.
    table.remove(circuit)
    local way = grid.get_middle(last) - circuit[#circuit]
    local faces_east = math.abs(way.x) >= math.abs(way.z)
    local through = if faces_east then vector.create(math.sign(way.x), 0, 0) else vector.create(0, 0, math.sign(way.z))
    local top = grid.get_middle(last) + vector.create(0, 1, 0)
    table.insert(level.parts, {
        shape = "box" :: "box",
        low = top - vector.create(2, 1, 2),
        size = vector.create(4, 1, 4),
    })
    level.exit = { at = top, side = if faces_east then "east" else "south" }
    table.insert(circuit, top)
    table.insert(circuit, top + through * 2)
end

local function describe_room(plan: Plan, number: number): string
    local room = plan.rooms[number]
    if number == plans.START then
        return "lookout"
    elseif number == plans.GOAL then
        return "exit room"
    elseif plans.has_key(plan, number) then
        return "key room"
    end
    return if room.stairs then "tall hall" elseif #room.floors == 1 then "closet" else "room"
end

local function add_chasm(level: types.Level, plan: Plan)
    local top = grid.get_middle(vector.create(0, grid.STOREYS, 0)).y - 1
    local air = {}
    for _, rect in rects.split(rooms.get_ground(plan.chasm)) do
        local low = vector.create(rect.west, 0, rect.north)
        local size = vector.create(rect.east - rect.west, top, rect.south - rect.north)
        table.insert(air, { low = low, size = size })
        table.insert(level.objects, {
            kind = "pit",
            at = low + vector.create(size.x / 2, 0, size.z / 2),
            values = { size = vector.create(size.x, PIT_HEIGHT, size.z) * lattice.CELL_METRES },
        })
    end
    table.insert(level.spaces, air)
    table.insert(level.room_names, "chasm")
end

local function make_level(request: types.Request, plan: Plan, parts: { types.Part }, chance: Chance): types.Level
    local built = rooms.build(plan, chance)
    local level: types.Level = {
        attempt = 0,
        spaces = built.air,
        parts = parts,
        objects = {},
        circuit = {},
        room_names = {},
        drops = {},
        doors = {},
    }
    for number in plan.rooms do
        level.room_names[number] = describe_room(plan, number)
    end
    for _, part in built.parts do
        table.insert(level.parts, part)
    end
    add_chasm(level, plan)
    -- The way in ends at the first room's wall.
    local entrance = request.entrance
    local wall = grid.get_middle(grid.ENTRANCE).x - grid.HALF + 1
    table.insert(level.spaces, {
        {
            low = entrance - vector.create(0, 0, lattice.PASSAGE_HALF_WIDTH),
            size = vector.create(wall - entrance.x, lattice.PASSAGE_HEIGHT, 2 * lattice.PASSAGE_HALF_WIDTH),
        },
    })
    for _, hole in plan.holes do
        local above = grid.get_middle(hole.place)
        table.insert(level.drops, { from = above - vector.create(0, grid.STOREY_CELLS, 0), to = above })
    end
    add_lock(level, plan)
    add_spawners(level, plan, chance)
    add_chests(level, plan, chance, built.corners)
    add_solid(level, "bind_point", built.corners[plans.START], BIND_POINT_SIZE)
    add_circuit(level, plan)
    return level
end

function chasm.generate(request: types.Request): types.Level?
    for attempt = request.first_attempt, MAX_ATTEMPTS - 1 do
        local chance = request:make_chance(attempt)
        local plan = plans.make(chance)
        local parts = if plan then walkways.make_parts(plan) else {}
        if plan and can_see_goal(plan, parts) then
            local level = make_level(request, plan, parts, chance)
            level.attempt = attempt
            return level
        end
    end
    return nil
end

return chasm
