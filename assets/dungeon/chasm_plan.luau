-- Plans a dungeon around a chasm. It first chooses the chasm's shape, and then adds
-- rooms one by one at the ends of walkways. Everything added this way can be walked
-- both ways, so nobody gets stuck. Shortcuts come last.

local grid = require("./chasm_grid")
local goals = require("./goals")
local lattice = require("./lattice")
local rects = require("./rects")
local types = require("@dungeon")

type Side = types.Side
type Chance = types.Chance
type Rect = rects.Rect

local plans = {}

-- Rooms are numbered, and these two come first.
plans.START = 1
plans.GOAL = 2

-- A room that is two storeys high. Its upper floor is on `up_side`, and a ramp leads
-- there along the wall on `ramp_side`.
export type Stairs = { up_side: Side, ramp_side: Side, foot: vector }

export type Room = {
    -- In places, and they may overlap.
    rects: { Rect },
    storey: number,
    stairs: Stairs?,
    -- The places that one can stand on.
    floors: { vector },
}

-- An opening that leads out of a room, to a walkway or another room.
export type Door = { place: vector, side: Side }

export type Tile = {
    place: vector,
    arms: { [Side]: boolean },
    half_width: number,
    -- Has a gap in the middle that has to be jumped.
    is_broken: boolean,
    -- The walls along which it is wider.
    balconies: { [Side]: boolean },
}

-- From its upper end it goes down one storey over two places.
export type Slope = { top: vector, side: Side }

-- `via` has points to walk through on the way, in cells.
export type Edge = { to: vector, via: { vector } }

-- A key for the goal's door. It lies at its place, or a baddie there carries it.
export type Key = { place: vector, is_carried: boolean }

export type Plan = {
    chasm: { Rect },
    rooms: { Room },
    -- The number of the room in each place.
    owners: { [number]: number },
    has_floor: { [number]: boolean },
    doors: { Door },
    -- The sides of places that have a door, or cannot have one.
    used_sides: { [number]: boolean },
    tiles: { Tile },
    tile_at: { [number]: Tile },
    slopes: { Slope },
    -- Places in the chasm that are taken by a slope or a pillar.
    is_blocked: { [number]: boolean },
    edges: { [number]: { Edge } },
    -- The upper place of each hole, and the corner of the place that it is in.
    holes: { { place: vector, corner: vector } },
    pillar: { place: vector, side: Side }?,
    goal_door: Door,
    keys: { Key },
}

-- A way through the chasm. headings[i] leads from nodes[i] to nodes[i + 1].
type Route = { nodes: { vector }, headings: { Side }, slopes: { Slope } }

local TRIES = 120
-- The fewest steps from the entrance to the key and on to the goal, about 25 s.
local LEAST_STEPS = 18

local function choose<T>(chance: Chance, list: { T }): T
    return list[1 + chance:choose_below(#list)]
end

local function is_lucky(chance: Chance, percent: number): boolean
    return chance:choose_below(100) < percent
end

local function is_chasm(plan: Plan, place: vector): boolean
    return place.y >= 0 and place.y < grid.STOREYS and rects.has_point(plan.chasm, place.x, place.z)
end
plans.is_chasm = is_chasm

local function connect(plan: Plan, a: vector, b: vector, via: { vector })
    local back = {}
    for index = #via, 1, -1 do
        table.insert(back, via[index])
    end
    for _, edge in { { from = a, to = b, via = via }, { from = b, to = a, via = back } } do
        local index = grid.get_index(edge.from)
        local list = plan.edges[index] or {}
        table.insert(list, { to = edge.to, via = edge.via })
        plan.edges[index] = list
    end
end

-- Returns the number of steps from a place to all that can be walked to. The goal's
-- door counts as closed.
local function measure_steps(plan: Plan, from: vector): { [number]: number }
    local steps = { [grid.get_index(from)] = 0 }
    local queue = { from }
    local next = 1
    while next <= #queue do
        local place = queue[next]
        next += 1
        for _, edge in plan.edges[grid.get_index(place)] or {} do
            local index = grid.get_index(edge.to)
            if steps[index] == nil and plan.owners[index] ~= plans.GOAL then
                steps[index] = steps[grid.get_index(place)] + 1
                table.insert(queue, edge.to)
            end
        end
    end
    return steps
end
plans.measure_steps = measure_steps

-- Returns the places on the shortest way, without the first. Ignores doors.
function plans.find_way(plan: Plan, from: vector, to: vector): { Edge }
    local before: { [number]: { place: vector, edge: Edge } } = {}
    local queue = { from }
    local next = 1
    while next <= #queue and queue[next] ~= to do
        local place = queue[next]
        next += 1
        for _, edge in plan.edges[grid.get_index(place)] or {} do
            local index = grid.get_index(edge.to)
            if before[index] == nil and edge.to ~= from then
                before[index] = { place = place, edge = edge }
                table.insert(queue, edge.to)
            end
        end
    end
    local way = {}
    local at = to
    while at ~= from do
        local step = before[grid.get_index(at)]
        if step == nil then
            return {}
        end
        table.insert(way, 1, step.edge)
        at = step.place
    end
    return way
end

-- The chasm --------------------------------------------------------------------

type Shape = (chance: Chance) -> { Rect }

-- Each starts at the west side, with its north side at 0.
local SHAPES: { Shape } = {
    -- Square.
    function(chance)
        return { rects.make(0, 0, 4, 3 + chance:choose_below(2)) }
    end,
    -- Long, from north to south.
    function(chance)
        return { rects.make(0, 0, 2 + chance:choose_below(2), 7 + chance:choose_below(2)) }
    end,
    -- Long, away from the entrance.
    function(chance)
        return { rects.make(0, 0, 6, 2 + chance:choose_below(2)) }
    end,
    -- With a bend.
    function(chance)
        local length = 6 + chance:choose_below(2)
        return { rects.make(0, 0, 2, length), rects.make(0, length - 3, 5, length) }
    end,
    -- Two, with a narrow gap between them.
    function(chance)
        local north = 1 + chance:choose_below(2)
        return { rects.make(0, 0, 3, 3), rects.make(1, 2, 2, 5), rects.make(0, 4, 3 + north, 7) }
    end,
    -- With a tower in it.
    function(_chance)
        return { rects.make(0, 0, 5, 2), rects.make(0, 3, 5, 5), rects.make(0, 1, 2, 4), rects.make(3, 1, 5, 4) }
    end,
}

local function choose_chasm(chance: Chance): { Rect }
    local shape = choose(chance, SHAPES)(chance)
    local width, depth = 0, 0
    for _, rect in shape do
        width = math.max(width, rect.east)
        depth = math.max(depth, rect.south)
    end
    local west = 1 + chance:choose_below(math.min(2, grid.WIDTH - width - 1))
    -- The entrance has to be beside it.
    local row = grid.ENTRANCE.z
    local first = math.max(1, row - depth + 1)
    local last = math.min(row, grid.DEPTH - depth)
    local north = first + chance:choose_below(math.max(last - first + 1, 1))
    local is_mirrored = is_lucky(chance, 50)
    local moved = {}
    for index, rect in shape do
        local top, bottom = north + rect.north, north + rect.south
        if is_mirrored then
            top, bottom = grid.DEPTH - bottom, grid.DEPTH - top
        end
        moved[index] = rects.make(west + rect.west, top, west + rect.east, bottom)
    end
    return moved
end

-- Rooms ------------------------------------------------------------------------

local function gather_columns(list: { Rect }): { vector }
    local columns = {}
    for _, rect in rects.split(list) do
        for x = rect.west, rect.east - 1 do
            for z = rect.north, rect.south - 1 do
                table.insert(columns, vector.create(x, 0, z))
            end
        end
    end
    return columns
end

local function is_free(plan: Plan, columns: { vector }, storey: number): boolean
    for _, column in columns do
        local place = column + vector.create(0, storey, 0)
        if not grid.is_inside(place) or is_chasm(plan, place) or plan.owners[grid.get_index(place)] then
            return false
        end
    end
    return true
end

-- Joins two floors that are next to each other in the same room.
local function connect_floors(plan: Plan, floors: { vector })
    for _, place in floors do
        for _, side in { "east", "south" } :: { Side } do
            local neighbor = grid.get_neighbor(place, side)
            if table.find(floors, neighbor) then
                connect(plan, place, neighbor, {})
            end
        end
    end
end

-- Returns the points at the foot and the top of the ramp in a room with stairs.
local function get_ramp_points(stairs: Stairs): (vector, vector)
    local up = lattice.DIRECTIONS[stairs.up_side]
    local across = lattice.DIRECTIONS[stairs.ramp_side] * 4
    local foot = grid.get_middle(stairs.foot) + across
    local top = foot + up * (4 * grid.HALF - 6) + vector.create(0, grid.STOREY_CELLS, 0)
    return foot - up * 3, top
end

local function add_room(plan: Plan, room: Room): number
    table.insert(plan.rooms, room)
    local number = #plan.rooms
    for _, column in gather_columns(room.rects) do
        for storey = room.storey, room.storey + (if room.stairs then 1 else 0) do
            plan.owners[grid.get_index(column + vector.create(0, storey, 0))] = number
        end
    end
    for _, place in room.floors do
        plan.has_floor[grid.get_index(place)] = true
    end
    connect_floors(plan, room.floors)
    local stairs = room.stairs
    if stairs then
        local up = lattice.DIRECTIONS[stairs.up_side]
        local foot, top = get_ramp_points(stairs)
        connect(plan, stairs.foot, stairs.foot + up * 2 + vector.create(0, 1, 0), { foot, top })
        -- The ramp is in the way of doors here.
        plan.used_sides[grid.get_side_index(stairs.foot, stairs.ramp_side)] = true
        plan.used_sides[grid.get_side_index(stairs.foot + up, stairs.ramp_side)] = true
    end
    return number
end

-- Finds space for a room with a floor at `place`.
local function find_room(plan: Plan, chance: Chance, place: vector): Room?
    for _ = 1, 8 do
        local width, depth = 1 + chance:choose_below(3), 1 + chance:choose_below(3)
        local west, north = place.x - chance:choose_below(width), place.z - chance:choose_below(depth)
        local list = { rects.make(west, north, west + width, north + depth) }
        if is_lucky(chance, 35) then
            local x, z = west + chance:choose_below(width), north + chance:choose_below(depth)
            local more_west, more_north = x - chance:choose_below(2), z - chance:choose_below(2)
            table.insert(list, rects.make(more_west, more_north, more_west + 2, more_north + 2))
        end
        local columns = gather_columns(list)
        if #columns <= 7 and is_free(plan, columns, place.y) then
            local floors = {}
            for index, column in columns do
                floors[index] = column + vector.create(0, place.y, 0)
            end
            return { rects = list, storey = place.y, floors = floors }
        end
    end
    return nil
end

-- Finds space for a room of two storeys with a floor at `place`, above or below.
local function find_tall_room(plan: Plan, chance: Chance, place: vector): Room?
    for _ = 1, 8 do
        local up_side = choose(chance, lattice.SIDES)
        local ramp_side = choose(chance, grid.get_turns(up_side))
        local up, ramp = lattice.DIRECTIONS[up_side], lattice.DIRECTIONS[ramp_side]
        local depth = 1 + chance:choose_below(2)
        local is_from_above = is_lucky(chance, 50)
        local along = if is_from_above then 2 else chance:choose_below(3)
        local foot = place - up * along + ramp * chance:choose_below(depth)
        if is_from_above then
            foot -= vector.create(0, 1, 0)
        end
        local far = foot + up * 2 - ramp * (depth - 1)
        local rect = rects.make_between(vector.min(foot, far), vector.max(foot, far) + vector.create(1, 0, 1))
        local columns = gather_columns({ rect })
        if is_free(plan, columns, foot.y) and is_free(plan, columns, foot.y + 1) then
            local floors = {}
            for _, column in columns do
                table.insert(floors, column + vector.create(0, foot.y, 0))
            end
            for step = 0, depth - 1 do
                table.insert(floors, foot + up * 2 - ramp * step + vector.create(0, 1, 0))
            end
            return {
                rects = { rect },
                storey = foot.y,
                floors = floors,
                stairs = { up_side = up_side, ramp_side = ramp_side, foot = foot },
            }
        end
    end
    return nil
end

-- Walkways ---------------------------------------------------------------------

-- Returns the floors of a room beside the chasm, and the sides that face it.
local function find_exits(plan: Plan, room: Room): { Door }
    local exits = {}
    for _, place in room.floors do
        for _, side in lattice.SIDES do
            local is_used = plan.used_sides[grid.get_side_index(place, side)]
            if not is_used and is_chasm(plan, grid.get_neighbor(place, side)) then
                table.insert(exits, { place = place, side = side })
            end
        end
    end
    return exits
end

local function is_blocked_by_tile(plan: Plan, place: vector): boolean
    local tile = plan.tile_at[grid.get_index(place)]
    return plan.is_blocked[grid.get_index(place)] or (tile ~= nil and tile.is_broken)
end

-- Checks the two columns of a slope, on both of its storeys.
local function can_have_slope(plan: Plan, first: vector, second: vector, change: number): boolean
    for _, column in { first, second } do
        for _, place in { column, column + vector.create(0, change, 0) } do
            local index = grid.get_index(place)
            if not is_chasm(plan, place) or plan.tile_at[index] or plan.is_blocked[index] then
                return false
            end
        end
    end
    return true
end

-- Goes through the chasm to its other side. It may turn after some steps, and go up
-- or down a storey.
local function find_route(plan: Plan, chance: Chance, from: Door, slope_percent: number): Route?
    local turn_at = if is_lucky(chance, 40) then 1 + chance:choose_below(4) else 0
    local slope_at = if is_lucky(chance, slope_percent) then 1 + chance:choose_below(3) else 0
    local change = if is_lucky(chance, 70) then -1 else 1
    local route: Route = { nodes = { from.place }, headings = {}, slopes = {} }
    local heading = from.side
    local at = from.place
    for step = 1, 2 * grid.DEPTH do
        local next = grid.get_neighbor(at, heading)
        if step == slope_at then
            local after = grid.get_neighbor(next, heading)
            if not can_have_slope(plan, next, after, change) then
                return nil
            end
            local above = after + vector.create(0, change, 0)
            table.insert(
                route.slopes,
                if change < 0
                    then { top = next, side = heading }
                    else { top = above, side = lattice.OPPOSITES[heading] }
            )
            at = above
            continue
        end
        table.insert(route.headings, heading)
        table.insert(route.nodes, next)
        if not is_chasm(plan, next) then
            return if step > 1 then route else nil
        end
        if is_blocked_by_tile(plan, next) then
            return nil
        end
        at = next
        if step == turn_at then
            heading = choose(chance, grid.get_turns(heading))
        end
    end
    return nil
end

local function add_door(plan: Plan, place: vector, side: Side)
    local index = grid.get_side_index(place, side)
    if not plan.used_sides[index] then
        plan.used_sides[index] = true
        table.insert(plan.doors, { place = place, side = side })
    end
end

local function add_tile(plan: Plan, place: vector, half_width: number): Tile
    local index = grid.get_index(place)
    local tile = plan.tile_at[index]
    if tile == nil then
        tile = { place = place, arms = {}, half_width = half_width, is_broken = false, balconies = {} }
        plan.tile_at[index] = tile
        table.insert(plan.tiles, tile)
    end
    tile.half_width = math.max(tile.half_width, half_width)
    return tile
end

-- Returns the number of a tile on the route that can be broken: a new one that goes
-- straight on.
local function find_breakable(plan: Plan, route: Route): number?
    for index = 2, #route.nodes - 1 do
        local is_new = plan.tile_at[grid.get_index(route.nodes[index])] == nil
        if is_new and route.headings[index] == route.headings[index - 1] then
            return index
        end
    end
    return nil
end

local function add_route(plan: Plan, chance: Chance, route: Route, broken: number?)
    local half_width = if is_lucky(chance, 25) then 5 else 3
    local count = #route.nodes
    for index = 2, count - 1 do
        local tile = add_tile(plan, route.nodes[index], half_width)
        tile.is_broken = index == broken
        tile.arms[route.headings[index]] = true
        tile.arms[lattice.OPPOSITES[route.headings[index - 1]]] = true
        local neighbor = grid.get_neighbor(tile.place, route.headings[index])
        if not is_chasm(plan, neighbor) and is_lucky(chance, 50) and index ~= broken then
            tile.balconies[route.headings[index]] = true
        end
    end
    for index = 1, count - 1 do
        if index ~= broken and index + 1 ~= broken then
            connect(plan, route.nodes[index], route.nodes[index + 1], {})
        end
    end
    for _, slope in route.slopes do
        table.insert(plan.slopes, slope)
        for step = 0, 1 do
            local column = slope.top + lattice.DIRECTIONS[slope.side] * step
            plan.is_blocked[grid.get_index(column)] = true
            plan.is_blocked[grid.get_index(column - vector.create(0, 1, 0))] = true
        end
    end
    add_door(plan, route.nodes[1], route.headings[1])
    add_door(plan, route.nodes[count], lattice.OPPOSITES[route.headings[count - 1]])
end

-- Growing ----------------------------------------------------------------------

-- Returns true if a door on this side of a new room would open onto its ramp.
local function is_behind_ramp(room: Room, place: vector, side: Side): boolean
    local stairs = room.stairs
    if stairs == nil or side ~= stairs.ramp_side then
        return false
    end
    return place == stairs.foot or place == stairs.foot + lattice.DIRECTIONS[stairs.up_side]
end

-- Adds a room across the chasm from another. Returns its number.
local function add_room_across(plan: Plan, chance: Chance, from: Room): number?
    local exits = find_exits(plan, from)
    if #exits == 0 then
        return nil
    end
    local route = find_route(plan, chance, choose(chance, exits), 50)
    if route == nil then
        return nil
    end
    local place = route.nodes[#route.nodes]
    if not is_free(plan, { place }, 0) then
        return nil
    end
    local room = if is_lucky(chance, 35) then find_tall_room(plan, chance, place) else nil
    room = room or find_room(plan, chance, place)
    if room == nil or is_behind_ramp(room, place, lattice.OPPOSITES[route.headings[#route.headings]]) then
        return nil
    end
    local number = add_room(plan, room)
    add_route(plan, chance, route)
    return number
end

-- Adds a room right behind the wall of another. Returns its number.
local function add_room_beside(plan: Plan, chance: Chance, from: Room): number?
    local place = choose(chance, from.floors)
    local side = choose(chance, lattice.SIDES)
    local neighbor = grid.get_neighbor(place, side)
    if plan.used_sides[grid.get_side_index(place, side)] or not is_free(plan, { neighbor }, 0) then
        return nil
    end
    local room = find_room(plan, chance, neighbor)
    if room == nil then
        return nil
    end
    local number = add_room(plan, room)
    connect(plan, place, neighbor, {})
    add_door(plan, place, side)
    plan.used_sides[grid.get_side_index(neighbor, lattice.OPPOSITES[side])] = true
    return number
end

local function add_start(plan: Plan, chance: Chance): boolean
    local width = 0
    while width < grid.WIDTH and not is_chasm(plan, grid.ENTRANCE + vector.create(width, 0, 0)) do
        width += 1
    end
    local row = grid.ENTRANCE.z
    local list = { rects.make(0, row - chance:choose_below(2), width, row + 1 + chance:choose_below(2)) }
    local columns = gather_columns(list)
    if width == grid.WIDTH or not is_free(plan, columns, grid.ENTRANCE.y) then
        return false
    end
    local floors = {}
    for index, column in columns do
        floors[index] = column + vector.create(0, grid.ENTRANCE.y, 0)
    end
    add_room(plan, { rects = list, storey = grid.ENTRANCE.y, floors = floors })
    plan.used_sides[grid.get_side_index(grid.ENTRANCE, "west")] = true
    return true
end

-- The goal is a room low down, with a single door that opens onto the chasm.
local function add_goal(plan: Plan, chance: Chance): boolean
    for _ = 1, TRIES do
        local from: Room = choose(chance, plan.rooms)
        local exits = find_exits(plan, from)
        if #exits == 0 then
            continue
        end
        local route = find_route(plan, chance, choose(chance, exits), 60)
        if route == nil then
            continue
        end
        local place = route.nodes[#route.nodes]
        local landing = route.nodes[#route.nodes - 1]
        local is_low = place.y < grid.ENTRANCE.y - 1
        if is_low and is_chasm(plan, landing) and is_free(plan, { place }, 0) then
            local room = find_room(plan, chance, place)
            if room and #room.floors >= 2 then
                add_room(plan, room)
                add_route(plan, chance, route)
                plan.goal_door = plan.doors[#plan.doors]
                return true
            end
        end
    end
    return false
end

-- Gives the goal its number, and the room that had it the last one.
local function move_goal(plan: Plan)
    local last = #plan.rooms
    plan.rooms[plans.GOAL], plan.rooms[last] = plan.rooms[last], plan.rooms[plans.GOAL]
    for index, owner in plan.owners do
        if owner == last then
            plan.owners[index] = plans.GOAL
        elseif owner == plans.GOAL then
            plan.owners[index] = last
        end
    end
end

-- Shortcuts --------------------------------------------------------------------

local function has_owner_other_than_goal(plan: Plan, place: vector): boolean
    local index = grid.get_index(place)
    return plan.has_floor[index] == true and plan.owners[index] ~= plans.GOAL
end

-- Adds a walkway between rooms that are far apart to walk. Some are broken.
local function add_shortcut(plan: Plan, chance: Chance): boolean
    local number = 1 + chance:choose_below(#plan.rooms)
    local exits = find_exits(plan, plan.rooms[number])
    if number == plans.GOAL or #exits == 0 then
        return false
    end
    local route = find_route(plan, chance, choose(chance, exits), 40)
    if route == nil then
        return false
    end
    local to = route.nodes[#route.nodes]
    local side = lattice.OPPOSITES[route.headings[#route.headings]]
    if not has_owner_other_than_goal(plan, to) or plan.used_sides[grid.get_side_index(to, side)] then
        return false
    end
    local steps = measure_steps(plan, route.nodes[1])[grid.get_index(to)] or 0
    if steps < 2 * #route.nodes then
        return false
    end
    add_route(plan, chance, route, if is_lucky(chance, 40) then find_breakable(plan, route) else nil)
    return true
end

-- Adds a doorway between rooms that share a wall but are far apart to walk.
local function add_side_door(plan: Plan, chance: Chance)
    local room = plan.rooms[plans.GOAL + chance:choose_below(#plan.rooms - 1)]
    local place = choose(chance, room.floors)
    local side = choose(chance, lattice.SIDES)
    local neighbor = grid.get_neighbor(place, side)
    local behind = grid.get_side_index(neighbor, lattice.OPPOSITES[side])
    if
        not has_owner_other_than_goal(plan, place)
        or not has_owner_other_than_goal(plan, neighbor)
        or plan.used_sides[grid.get_side_index(place, side)]
        or plan.used_sides[behind]
        or (measure_steps(plan, place)[grid.get_index(neighbor)] or 0) < 6
    then
        return
    end
    connect(plan, place, neighbor, {})
    add_door(plan, place, side)
    plan.used_sides[behind] = true
end

-- Adds a hole in a floor, to the room below.
local function add_hole(plan: Plan, chance: Chance): boolean
    local room = choose(chance, plan.rooms)
    local place = choose(chance, room.floors)
    local below = place - vector.create(0, 1, 0)
    local lower = plan.owners[grid.get_index(below)]
    if room.stairs or not has_owner_other_than_goal(plan, place) or not has_owner_other_than_goal(plan, below) then
        return false
    end
    if plan.rooms[lower].stairs then
        return false
    end
    local corner = vector.create(chance:choose_below(2) * 2 - 1, 0, chance:choose_below(2) * 2 - 1)
    table.insert(plan.holes, { place = place, corner = corner })
    return true
end

-- Adds a pillar that only a jump from a walkway leads to.
local function add_pillar(plan: Plan, chance: Chance): boolean
    local tile = choose(chance, plan.tiles)
    local side = choose(chance, lattice.SIDES)
    local place = grid.get_neighbor(tile.place, side)
    if tile.is_broken or tile.arms[side] or not is_chasm(plan, place) then
        return false
    end
    for storey = 0, place.y do
        local index = grid.get_index(vector.create(place.x, storey, place.z))
        if plan.is_blocked[index] or plan.tile_at[index] then
            return false
        end
    end
    for storey = 0, place.y do
        plan.is_blocked[grid.get_index(vector.create(place.x, storey, place.z))] = true
    end
    plan.pillar = { place = place, side = side }
    return true
end

local function try_repeatedly(tries: number, wanted: number, add: () -> boolean): number
    local done = 0
    for _ = 1, tries do
        if done < wanted and add() then
            done += 1
        end
    end
    return done
end

-- Puts the first key far from the goal's door, and the others far from that, from each
-- other and from the entrance. Returns false if there are not enough rooms.
local function choose_keys(plan: Plan, chance: Chance): boolean
    local door = plan.goal_door
    local near = { measure_steps(plan, grid.get_neighbor(door.place, door.side)) }
    local used = { [plans.START] = true, [plans.GOAL] = true }
    for _, is_carried in goals.choose_keys(chance) do
        local furthest = 0
        local chosen: vector?
        for number, room in plan.rooms do
            for _, place in if used[number] then {} else room.floors do
                local distance = math.huge
                for _, steps in near do
                    distance = math.min(distance, steps[grid.get_index(place)] or 0)
                end
                if distance > furthest then
                    furthest = distance
                    chosen = place
                end
            end
        end
        if chosen == nil then
            return false
        end
        table.insert(plan.keys, { place = chosen, is_carried = is_carried })
        used[plan.owners[grid.get_index(chosen)]] = true
        if #near == 1 then
            table.insert(near, measure_steps(plan, grid.ENTRANCE))
        end
        table.insert(near, measure_steps(plan, chosen))
    end
    return true
end

-- Returns true if a key belongs in this room.
function plans.has_key(plan: Plan, room: number): boolean
    for _, key in plan.keys do
        if plan.owners[grid.get_index(key.place)] == room then
            return true
        end
    end
    return false
end

-- Returns the places on the main way: the entrance, each key and the goal.
local function get_stops(plan: Plan): { vector }
    local stops = { grid.ENTRANCE }
    for _, key in plan.keys do
        table.insert(stops, key.place)
    end
    table.insert(stops, plan.goal_door.place)
    return stops
end

-- Returns the places in reach of a drop, or of a jump through a window.
local function find_drops(plan: Plan, place: vector): { vector }
    local drops = {}
    local reach = { vector.zero, vector.create(1, 0, 0), vector.create(-1, 0, 0), vector.create(0, 0, 1), vector.create(0, 0, -1) }
    for storeys = 0, place.y do
        for _, aside in reach do
            local below = place + aside - vector.create(0, storeys, 0)
            if plan.tile_at[grid.get_index(below)] and (storeys > 0 or not is_chasm(plan, place)) then
                table.insert(drops, below)
            end
        end
    end
    return drops
end

-- Returns the steps of the shortest way, with drops, or a large number without one.
local function count_steps(plan: Plan, from: vector, to: vector): number
    local steps = { [grid.get_index(from)] = 0 }
    local queue = { from }
    local next = 1
    while next <= #queue do
        local place = queue[next]
        next += 1
        local so_far = steps[grid.get_index(place)]
        if place == to then
            return so_far
        end
        local neighbors = find_drops(plan, place)
        for _, edge in plan.edges[grid.get_index(place)] or {} do
            table.insert(neighbors, edge.to)
        end
        for _, neighbor in neighbors do
            local index = grid.get_index(neighbor)
            if steps[index] == nil then
                steps[index] = so_far + 1
                table.insert(queue, neighbor)
            end
        end
    end
    return 1000
end

-- Returns the number of storeys on which the main way is in the chasm.
local function count_storeys(plan: Plan): number
    local storeys: { [number]: boolean } = {}
    local count = 0
    local stops = get_stops(plan)
    for index = 2, #stops do
        for _, edge in plans.find_way(plan, stops[index - 1], stops[index]) do
            if is_chasm(plan, edge.to) and not storeys[edge.to.y] then
                storeys[edge.to.y] = true
                count += 1
            end
        end
    end
    return count
end

local function add_rooms(plan: Plan, chance: Chance): boolean
    local wanted = 7 + chance:choose_below(3)
    local last = plans.START
    for _ = 1, TRIES do
        if #plan.rooms >= wanted then
            break
        end
        -- Mostly goes on from the last room, so that the way gets long.
        local from = plan.rooms[if is_lucky(chance, 65) then last else 1 + chance:choose_below(#plan.rooms)]
        local number = if is_lucky(chance, 80)
            then add_room_across(plan, chance, from)
            else add_room_beside(plan, chance, from)
        last = number or last
    end
    return #plan.rooms >= wanted - 1
end

-- Returns nil if it does not work out.
function plans.make(chance: Chance): Plan?
    local plan: Plan = {
        chasm = choose_chasm(chance),
        rooms = {},
        owners = {},
        has_floor = {},
        doors = {},
        used_sides = {},
        tiles = {},
        tile_at = {},
        slopes = {},
        is_blocked = {},
        edges = {},
        holes = {},
        goal_door = { place = vector.zero, side = "east" },
        keys = {},
    }
    if not add_start(plan, chance) or not add_rooms(plan, chance) or not add_goal(plan, chance) then
        return nil
    end
    move_goal(plan)
    local shortcuts = try_repeatedly(TRIES, 2, function()
        return add_shortcut(plan, chance)
    end)
    for _ = 1, 40 do
        add_side_door(plan, chance)
    end
    if not choose_keys(plan, chance) then
        return nil
    end
    local steps = 0
    local stops = get_stops(plan)
    for index = 2, #stops do
        steps += count_steps(plan, stops[index - 1], stops[index])
    end
    if shortcuts == 0 or steps < LEAST_STEPS or count_storeys(plan) < 3 then
        return nil
    end
    try_repeatedly(40, 1, function()
        return add_hole(plan, chance)
    end)
    try_repeatedly(30, 1, function()
        return add_pillar(plan, chance)
    end)
    return plan
end

return plans
