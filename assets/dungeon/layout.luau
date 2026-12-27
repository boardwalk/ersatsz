-- Puts the rooms and passages of a plan into the lattice. docs/dungeons.md
-- explains how.

local lattice = require("@game/dungeon/lattice")
local plans = require("@game/dungeon/plan")
local rooms = require("@game/dungeon/rooms")
local types = require("@dungeon")

type Side = types.Side
type Plan = plans.Plan
type Passage = plans.Passage
type Design = rooms.Design
type Doorway = rooms.Doorway

-- Never changed, but replaced when a doorway is used.
export type PlacedRoom = {
    design: Design,
    -- Its north-west corner, on its lowest floor.
    spot: vector,
    -- The doorways in use.
    used: { [number]: boolean },
}

export type Route = {
    from_doorway: number,
    to_doorway: number,
    -- The spots where the passage can turn, between the two doorways.
    bends: { vector },
}

export type Layout = {
    rooms: { [number]: PlacedRoom },
    routes: { [number]: Route },
    -- The start room's doorway to the outside.
    entrance_doorway: number,
}

local layouts = {}

-- Starting over is faster than trying every way to go on from a bad start.
local SPARE_PLACEMENTS = 6
local PLACEMENTS_PER_ROOM = 2

local NOBODY = 0

-- A room to put beside one that is already there.
type Stage = {
    room: number,
    neighbour: number,
    passage: number,
    -- The other passages that have both their rooms from now on.
    loops: { number },
}

-- One way to put a room there. It may not fit.
type Option = {
    design: Design,
    doorway: number,
    neighbour_doorway: number,
    -- The floor of the doorway.
    floor: number,
}

-- Every spot has at most one owner: a room or a bend, by number. Bends are
-- numbered after the rooms. The spots of a column are together in `owners`.
type State = {
    layout: Layout,
    owners: { number },
    bend_count: number,
}

type Fitter = {
    plan: Plan,
    -- The number of columns and floors.
    size: vector,
    chance: types.Chance,
    state: State,
}

local function copy_state(state: State): State
    return {
        layout = {
            rooms = table.clone(state.layout.rooms),
            routes = table.clone(state.layout.routes),
            entrance_doorway = state.layout.entrance_doorway,
        },
        owners = table.clone(state.owners),
        bend_count = state.bend_count,
    }
end

-- Returns the numbers from 1 to `count` in random order.
local function shuffle(count: number, chance: types.Chance): { number }
    local order = table.create(count, 0)
    for index = 1, count do
        order[index] = index
    end
    for last = count, 2, -1 do
        local other = chance:choose_below(last) + 1
        order[last], order[other] = order[other], order[last]
    end
    return order
end

local function get_doorway_spot(room: PlacedRoom, doorway: Doorway): vector
    return room.spot + lattice.get_spot(doorway.sill)
end

local function is_same_column(a: vector, b: vector): boolean
    return a.x == b.x and a.z == b.z
end

local function get_index(size: vector, spot: vector): number
    return (spot.z * size.x + spot.x) * size.y + spot.y + 1
end

-- Returns true if some floors of a column, from `spot` up, have no owner but
-- `owner`.
local function is_free(fitter: Fitter, spot: vector, count: number, owner: number): boolean
    local size = fitter.size
    if spot.x < 0 or spot.x >= size.x or spot.z < 0 or spot.z >= size.z or spot.y < 0 or spot.y + count > size.y then
        return false
    end
    local owners = fitter.state.owners
    local first = get_index(size, spot)
    for index = first, first + count - 1 do
        local current = owners[index]
        if current ~= NOBODY and current ~= owner then
            return false
        end
    end
    return true
end

local function set_owner(fitter: Fitter, spot: vector, count: number, owner: number)
    local first = get_index(fitter.size, spot)
    for index = first, first + count - 1 do
        fitter.state.owners[index] = owner
    end
end

-- The air of a bend reaches into the floor above.
local BEND_FLOORS = 2
-- The air of a ramp goes from the lower floor to above the upper one, in the
-- columns at both its ends.
local RAMP_FLOORS = 3

local function move_down(spot: vector, floor: number): vector
    return vector.create(spot.x, math.min(spot.y, floor), spot.z)
end

local function has_ramp_space(fitter: Fitter, spot: vector, other_floor: number, owner: number): boolean
    return spot.y == other_floor or is_free(fitter, move_down(spot, other_floor), RAMP_FLOORS, owner)
end

local function add_ramp_space(fitter: Fitter, spot: vector, other_floor: number, owner: number)
    if spot.y ~= other_floor then
        set_owner(fitter, move_down(spot, other_floor), RAMP_FLOORS, owner)
    end
end

local function has_block_space(fitter: Fitter, design: Design, corner: vector): boolean
    for x = 0, design.size.x - 1 do
        for z = 0, design.size.z - 1 do
            if not is_free(fitter, corner + vector.create(x, 0, z), design.size.y, NOBODY) then
                return false
            end
        end
    end
    return true
end

local function add_block_space(fitter: Fitter, design: Design, corner: vector, owner: number)
    for x = 0, design.size.x - 1 do
        for z = 0, design.size.z - 1 do
            set_owner(fitter, corner + vector.create(x, 0, z), design.size.y, owner)
        end
    end
end

local function use_doorway(fitter: Fitter, room: number, doorway: number)
    local placed = table.clone(fitter.state.layout.rooms[room])
    placed.used = table.clone(placed.used)
    placed.used[doorway] = true
    fitter.state.layout.rooms[room] = placed
end

-- Finds the order to place the rooms in: outwards from the start.
local function find_stages(plan: Plan): { Stage }
    local stages: { Stage } = {}
    local is_placed: { [number]: boolean } = { [plans.START] = true }
    local is_ready: { [number]: boolean } = {}
    local function take_loops(): { number }
        local loops = {}
        for index, passage in plan.passages do
            if not is_ready[index] and is_placed[passage.from] and is_placed[passage.to] then
                is_ready[index] = true
                table.insert(loops, index)
            end
        end
        return loops
    end
    local queue = { plans.START }
    local head = 1
    while head <= #queue do
        local current = queue[head]
        for index, passage in plan.passages do
            local next = if passage.from == current then passage.to else passage.from
            if (passage.from == current or passage.to == current) and not is_placed[next] then
                is_placed[next] = true
                is_ready[index] = true
                table.insert(queue, next)
                table.insert(stages, { room = next, neighbour = current, passage = index, loops = take_loops() })
            end
        end
        head += 1
    end
    return stages
end

local function is_suitable(plan: Plan, design: Design, room: number): boolean
    local doorways_needed = if room == plans.START then 1 else 0
    local drops_needed = 0
    for _, passage in plan.passages do
        if passage.from == room or passage.to == room then
            doorways_needed += 1
        end
        if passage.is_drop and passage.to == room then
            drops_needed += 1
        end
    end
    local keys_needed = 0
    for _, key_room in plan.keys do
        if key_room == room then
            keys_needed += 1
        end
    end
    local drop_doorways = 0
    for _, doorway in design.doorways do
        if doorway.takes_drop then
            drop_doorways += 1
        end
    end
    return #design.doorways >= doorways_needed
        and drop_doorways >= drops_needed
        and #design.keys >= keys_needed
        and (design.gold_path ~= nil) == (room == plans.GOAL)
        and (room ~= plans.START or design.can_be_start)
end

-- Returns every rotation of every design that suits a room, in random order.
local function find_designs(fitter: Fitter, room: number): { Design }
    local designs: { Design } = {}
    local names = fitter.plan.designs[room]
    local candidates = if names then rooms.DESIGNS else rooms.COMMON_DESIGNS
    for _, index in shuffle(#candidates, fitter.chance) do
        local rotations = candidates[index]
        local is_named = not names or table.find(names, rotations[1].name) ~= nil
        if is_named and is_suitable(fitter.plan, rotations[1], room) then
            for _, quarter in shuffle(#rotations, fitter.chance) do
                table.insert(designs, rotations[quarter])
            end
        end
    end
    return designs
end

-- Returns false if no design fits at the entrance.
local function put_start_room(fitter: Fitter, entrance: vector): boolean
    for _, design in find_designs(fitter, plans.START) do
        for index, doorway in design.doorways do
            local at = lattice.get_spot(doorway.sill)
            local spot = entrance - at
            if doorway.side == "west" and at.x == 0 and has_block_space(fitter, design, spot) then
                add_block_space(fitter, design, spot, plans.START)
                fitter.state.layout.rooms[plans.START] = { design = design, spot = spot, used = { [index] = true } }
                fitter.state.layout.entrance_doorway = index
                return true
            end
        end
    end
    return false
end

-- Returns the unused doorways in random order.
local function find_open_doorways(fitter: Fitter, room: PlacedRoom, for_drop: boolean): { number }
    local open = {}
    for _, index in shuffle(#room.design.doorways, fitter.chance) do
        if not room.used[index] and (not for_drop or room.design.doorways[index].takes_drop) then
            table.insert(open, index)
        end
    end
    return open
end

-- Returns the floors to try, best first. Level and down are twice as likely as
-- up.
local function choose_floors(fitter: Fitter, floor: number, stage: Stage): { number }
    local passage = fitter.plan.passages[stage.passage]
    if passage.is_drop then
        return { if passage.from == stage.neighbour then floor - 1 else floor + 1 }
    end
    local roll = fitter.chance:choose_below(5)
    if roll < 2 or (roll == 4 and fitter.plan.is_goal_lowest) then
        return { floor, floor - 1, floor + 1 }
    elseif roll < 4 then
        return { floor - 1, floor, floor + 1 }
    end
    return { floor + 1, floor, floor - 1 }
end

-- Pairs the doorways that can face each other.
local function find_options(fitter: Fitter, stage: Stage): { Option }
    local passage = fitter.plan.passages[stage.passage]
    local neighbour = fitter.state.layout.rooms[stage.neighbour]
    local comes_from_drop = passage.is_drop and passage.to == stage.neighbour
    local takes_drop = passage.is_drop and passage.to == stage.room
    local options: { Option } = {}
    for _, design in find_designs(fitter, stage.room) do
        for _, open in find_open_doorways(fitter, neighbour, comes_from_drop) do
            local open_doorway = neighbour.design.doorways[open]
            local side = lattice.OPPOSITES[open_doorway.side]
            local open_floor = get_doorway_spot(neighbour, open_doorway).y
            for _, index in shuffle(#design.doorways, fitter.chance) do
                local doorway = design.doorways[index]
                if doorway.side ~= side or (takes_drop and not doorway.takes_drop) then
                    continue
                end
                for _, floor in choose_floors(fitter, open_floor, stage) do
                    table.insert(options, {
                        design = design,
                        doorway = index,
                        neighbour_doorway = open,
                        floor = floor,
                    })
                end
            end
        end
    end
    return options
end

-- Returns false if the room or the ramp to it does not fit. If it does, the
-- fitter gets a new state.
local function put_room(fitter: Fitter, stage: Stage, option: Option): boolean
    local passage = fitter.plan.passages[stage.passage]
    local neighbour = fitter.state.layout.rooms[stage.neighbour]
    local other = neighbour.design.doorways[option.neighbour_doorway]
    local start = get_doorway_spot(neighbour, other)
    local beside = start + lattice.DIRECTIONS[other.side]
    local finish = vector.create(beside.x, option.floor, beside.z)
    local corner = finish - lattice.get_spot(option.design.doorways[option.doorway].sill)
    if
        not has_block_space(fitter, option.design, corner)
        or not passage.is_drop
            and not (
                has_ramp_space(fitter, finish, start.y, NOBODY)
                and has_ramp_space(fitter, start, finish.y, stage.neighbour)
            )
    then
        return false
    end
    fitter.state = copy_state(fitter.state)
    local layout = fitter.state.layout
    add_block_space(fitter, option.design, corner, stage.room)
    if not passage.is_drop then
        add_ramp_space(fitter, finish, start.y, stage.room)
        add_ramp_space(fitter, start, finish.y, stage.neighbour)
    end
    layout.rooms[stage.room] = { design = option.design, spot = corner, used = { [option.doorway] = true } }
    use_doorway(fitter, stage.neighbour, option.neighbour_doorway)
    local is_outward = passage.to == stage.room
    layout.routes[stage.passage] = {
        from_doorway = if is_outward then option.neighbour_doorway else option.doorway,
        to_doorway = if is_outward then option.doorway else option.neighbour_doorway,
        bends = {},
    }
    return true
end

local RISES = { 0, -1, 1 }

-- Checks if a passage can go from a spot to a bend in the next column.
local function can_bend(fitter: Fitter, from: vector, owner: number, next: vector): boolean
    return is_free(fitter, next, BEND_FLOORS, NOBODY)
        and has_ramp_space(fitter, next, from.y, NOBODY)
        and has_ramp_space(fitter, from, next.y, owner)
end

local function count_ways_on(fitter: Fitter, room: PlacedRoom, owner: number): number
    local count = 0
    for index, doorway in room.design.doorways do
        if room.used[index] then
            continue
        end
        local spot = get_doorway_spot(room, doorway)
        local next = spot + lattice.DIRECTIONS[doorway.side]
        for _, rise in RISES do
            if can_bend(fitter, spot, owner, next + vector.create(0, rise, 0)) then
                count += 1
                break
            end
        end
    end
    return count
end

-- Returns false if a room has fewer doorways with space in front of them than
-- passages that are still to come, from the stage `first` on.
local function has_ways_on(fitter: Fitter, stages: { Stage }, first: number): boolean
    local needed = table.create(fitter.plan.room_count, 0)
    local function count_ends(index: number)
        local passage = fitter.plan.passages[index]
        needed[passage.from] += 1
        needed[passage.to] += 1
    end
    for index = first, #stages do
        count_ends(stages[index].passage)
        for _, loop in stages[index].loops do
            count_ends(loop)
        end
    end
    for index, room in fitter.state.layout.rooms do
        if needed[index] > 0 and count_ways_on(fitter, room, index) < needed[index] then
            return false
        end
    end
    return true
end

-- A spot that a passage can get to: one of the first room's doorways, or a
-- bend.
type Reached = {
    spot: vector,
    -- The way it goes, or came.
    side: Side,
    previous: Reached?,
    from_doorway: number,
}

type End = {
    doorway: number,
    spot: vector,
    side: Side,
}

local function is_column_used(last: Reached, spot: vector): boolean
    local reached: Reached? = last
    while reached do
        if is_same_column(reached.spot, spot) then
            return true
        end
        reached = reached.previous
    end
    return false
end

-- Checks the last part of a passage, from its last bend to the doorway.
local function can_arrive(fitter: Fitter, passage: Passage, from: Reached, to: End): boolean
    local spot = from.spot
    local is_at_doorway = from.previous == nil
    if
        not is_same_column(spot, to.spot + lattice.DIRECTIONS[to.side])
        or (is_at_doorway and from.side ~= lattice.OPPOSITES[to.side])
        or is_column_used(from, to.spot)
    then
        return false
    end
    if passage.is_drop then
        return spot.y == to.spot.y + 1
    end
    return math.abs(spot.y - to.spot.y) <= 1
        and has_ramp_space(fitter, spot, to.spot.y, if is_at_doorway then passage.from else NOBODY)
        and has_ramp_space(fitter, to.spot, spot.y, passage.to)
end

local function add_route(fitter: Fitter, index: number, last: Reached, to: End)
    local passage = fitter.plan.passages[index]
    local spots = { to.spot }
    local reached: Reached? = last
    while reached do
        table.insert(spots, 1, reached.spot)
        reached = reached.previous
    end
    local owners = { passage.from }
    local bends = {}
    for at = 2, #spots - 1 do
        fitter.state.bend_count += 1
        owners[at] = fitter.plan.room_count + fitter.state.bend_count
        set_owner(fitter, spots[at], BEND_FLOORS, owners[at])
        table.insert(bends, spots[at])
    end
    owners[#spots] = passage.to
    for at = 2, #spots do
        if not passage.is_drop or at < #spots then
            add_ramp_space(fitter, spots[at - 1], spots[at].y, owners[at - 1])
            add_ramp_space(fitter, spots[at], spots[at - 1].y, owners[at])
        end
    end
    fitter.state.layout.routes[index] = {
        from_doorway = last.from_doorway,
        to_doorway = to.doorway,
        bends = bends,
    }
    use_doorway(fitter, passage.from, last.from_doorway)
    use_doorway(fitter, passage.to, to.doorway)
end

-- Finds a route with as few bends as possible, from all open doorways of the
-- first room at once.
local function connect_rooms(fitter: Fitter, index: number): boolean
    local passage = fitter.plan.passages[index]
    local from = fitter.state.layout.rooms[passage.from]
    local to = fitter.state.layout.rooms[passage.to]
    local all_reached: { Reached } = {}
    for _, doorway in find_open_doorways(fitter, from, false) do
        local design = from.design.doorways[doorway]
        table.insert(all_reached, {
            spot = get_doorway_spot(from, design),
            side = design.side,
            from_doorway = doorway,
        })
    end
    local ends: { End } = {}
    for _, doorway in find_open_doorways(fitter, to, passage.is_drop) do
        local design = to.design.doorways[doorway]
        table.insert(ends, { doorway = doorway, spot = get_doorway_spot(to, design), side = design.side })
    end
    local order = shuffle(#lattice.SIDES, fitter.chance)
    local seen: { [vector]: boolean } = {}
    local head = 1
    while head <= #all_reached do
        local reached = all_reached[head]
        for _, each in ends do
            if can_arrive(fitter, passage, reached, each) then
                add_route(fitter, index, reached, each)
                return true
            end
        end
        local is_at_doorway = reached.previous == nil
        local owner = if is_at_doorway then passage.from else NOBODY
        for _, side_index in order do
            local side = lattice.SIDES[side_index]
            local beside = reached.spot + lattice.DIRECTIONS[side]
            if (is_at_doorway and side ~= reached.side) or is_column_used(reached, beside) then
                continue
            end
            for _, rise in RISES do
                local next = beside + vector.create(0, rise, 0)
                if not seen[next] and can_bend(fitter, reached.spot, owner, next) then
                    seen[next] = true
                    table.insert(all_reached, {
                        spot = next,
                        side = side,
                        previous = reached,
                        from_doorway = reached.from_doorway,
                    })
                end
            end
        end
        head += 1
    end
    return false
end

local function connect_loops(fitter: Fitter, loops: { number }): boolean
    for _, loop in loops do
        if not connect_rooms(fitter, loop) then
            return false
        end
    end
    return true
end

local function is_goal_low_enough(fitter: Fitter): boolean
    local placed = fitter.state.layout.rooms
    for _, room in placed do
        if fitter.plan.is_goal_lowest and room.spot.y < placed[plans.GOAL].spot.y then
            return false
        end
    end
    return true
end

type Choice = {
    options: { Option },
    tried: number,
    before: State,
}

-- Returns nil if this attempt does not work out. Another one might. `size` is
-- the number of columns and floors, and `entrance` a spot on the west side.
function layouts.find(plan: Plan, size: vector, entrance: vector, chance: types.Chance): Layout?
    local fitter: Fitter = {
        plan = plan,
        size = size,
        chance = chance,
        state = {
            layout = { rooms = {}, routes = {}, entrance_doorway = 0 },
            owners = table.create(size.x * size.y * size.z, NOBODY),
            bend_count = 0,
        },
    }
    if not put_start_room(fitter, entrance) then
        return nil
    end
    local stages = find_stages(plan)
    local function make_choice(stage: Stage): Choice
        return { options = find_options(fitter, stage), tried = 0, before = fitter.state }
    end
    -- Takes back the last room when the next one fits nowhere.
    local choices = { make_choice(stages[1]) }
    local placements = 0
    local most_placements = SPARE_PLACEMENTS + PLACEMENTS_PER_ROOM * plan.room_count
    while #choices > 0 and placements < most_placements do
        local depth = #choices
        local choice = choices[depth]
        choice.tried += 1
        local option = choice.options[choice.tried]
        if option == nil then
            choices[depth] = nil
            continue
        end
        fitter.state = choice.before
        if not put_room(fitter, stages[depth], option) then
            continue
        end
        placements += 1
        if connect_loops(fitter, stages[depth].loops) and has_ways_on(fitter, stages, depth + 1) then
            if depth < #stages then
                table.insert(choices, make_choice(stages[depth + 1]))
            elseif is_goal_low_enough(fitter) then
                return fitter.state.layout
            end
        end
    end
    return nil
end

return layouts
