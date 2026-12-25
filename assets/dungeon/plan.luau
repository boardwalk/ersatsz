-- Makes the plan of a dungeon: its rooms and the passages between them, without
-- positions or sizes. docs/dungeons.md explains the rules.

local types = require("@dungeon")

export type Passage = {
    from: number,
    to: number,
    -- Too high to jump back up, so it only goes from `from` to `to`.
    is_drop: boolean,
    -- The key that opens its door. The door is at `from`, and opens without the
    -- key from the other side. Only passages that are not drops have one.
    lock: number?,
    -- Its door is at `to`, and has no key. It only opens from inside the passage.
    is_barred: boolean?,
}

export type Plan = {
    -- Rooms are numbered from 1. The first two are START and GOAL.
    room_count: number,
    passages: { Passage },
    -- The room that each key lies in.
    keys: { number },
    -- The names of the designs that suit a room. Without them, any common one does.
    designs: { [number]: { string } },
    -- The rooms with a chest, and with a bind point.
    chests: { number },
    bind_points: { number },
    -- No room may be lower than the goal.
    is_goal_lowest: boolean,
}

-- Walking through a passage: its number, or minus that to go from `to` to `from`.
export type Step = number

local plans = {}

local START = 1
local GOAL = 2
plans.START = START
plans.GOAL = GOAL

local MAX_LOCKS = 3
plans.MAX_LOCKS = MAX_LOCKS
-- The lattice allows four for each room. One is left free to make fitting
-- easier, and the start also needs a side for the entrance.
local MAX_PASSAGES = 3
local MAX_PASSAGES_AT_START = 2

-- The room of a key that is not placed yet.
local NOWHERE = 0

-- A state is a room and the set of keys that a player has, as one number:
-- room * KEY_SETS + keys, with one bit for each key.
local KEY_SETS = bit32.lshift(1, MAX_LOCKS)

local function get_key_bit(key: number): number
    return bit32.lshift(1, key - 1)
end

-- A plan with what is looked up all the time.
type Ways = {
    plan: Plan,
    -- The steps out of each room, by the number of the passage.
    steps: { { Step } },
    -- The keys that lie in each room.
    keys: { number },
}

local function make_ways(plan: Plan): Ways
    local steps: { { Step } } = {}
    for room = 1, plan.room_count do
        steps[room] = {}
    end
    for index, passage in plan.passages do
        if passage.from ~= GOAL then
            table.insert(steps[passage.from], index)
        end
        -- Whoever goes back through a barred door may find it shut again later.
        if not (passage.is_drop or passage.is_barred) and passage.to ~= GOAL then
            table.insert(steps[passage.to], -index)
        end
    end
    local keys = table.create(plan.room_count, 0)
    for key, room in plan.keys do
        if room ~= NOWHERE then
            keys[room] += get_key_bit(key)
        end
    end
    return { plan = plan, steps = steps, keys = keys }
end

function plans.get_room_before(plan: Plan, step: Step): number
    local passage = plan.passages[math.abs(step)]
    return if step > 0 then passage.from else passage.to
end

function plans.get_room_after(plan: Plan, step: Step): number
    local passage = plan.passages[math.abs(step)]
    return if step > 0 then passage.to else passage.from
end

local function can_take(ways: Ways, step: Step, keys: number): boolean
    local lock = ways.plan.passages[math.abs(step)].lock
    return lock == nil or step < 0 or bit32.btest(keys, get_key_bit(lock))
end

-- Finds every state that a player can get to, nearest first. Also returns the
-- number of moves to each, and the states just before it.
local function find_states(ways: Ways): ({ number }, { [number]: number }, { [number]: { number } })
    local plan = ways.plan
    local first = START * KEY_SETS
    local states = { first }
    local moves = { [first] = 0 }
    local before: { [number]: { number } } = { [first] = {} }
    local function add_state(state: number, from: number)
        local known = before[state]
        if known then
            table.insert(known, from)
        else
            before[state] = { from }
            moves[state] = moves[from] + 1
            table.insert(states, state)
        end
    end
    local head = 1
    while head <= #states do
        local state = states[head]
        local room, keys = state // KEY_SETS, state % KEY_SETS
        for _, step in ways.steps[room] do
            if can_take(ways, step, keys) then
                add_state(plans.get_room_after(plan, step) * KEY_SETS + keys, state)
            end
        end
        local left = bit32.band(ways.keys[room], bit32.bnot(keys))
        for key = 1, #plan.keys do
            if bit32.btest(left, get_key_bit(key)) then
                add_state(state + get_key_bit(key), state)
            end
        end
        head += 1
    end
    return states, moves, before
end

-- Returns the least number of moves to each room that can be reached.
local function count_moves_to_rooms(plan: Plan): { [number]: number }
    local states, moves = find_states(make_ways(plan))
    local by_room: { [number]: number } = {}
    for _, state in states do
        local room = state // KEY_SETS
        if by_room[room] == nil then
            by_room[room] = moves[state]
        end
    end
    return by_room
end

local function count_passages(plan: Plan, room: number): number
    local count = 0
    for _, passage in plan.passages do
        if passage.from == room or passage.to == room then
            count += 1
        end
    end
    return count
end

-- Checks the goal, the doors and the keys, but not if the plan can be solved.
local function is_well_formed(plan: Plan): boolean
    if plan.room_count < GOAL or #plan.keys > MAX_LOCKS or count_passages(plan, GOAL) ~= 1 then
        return false
    end
    local doors = table.create(#plan.keys, 0)
    for _, passage in plan.passages do
        if passage.from == GOAL then
            return false
        end
        local lock = passage.lock
        if lock then
            if doors[lock] ~= 0 or passage.is_drop or passage.is_barred then
                return false
            end
            doors[lock] = 1
        end
    end
    for key, room in plan.keys do
        if doors[key] ~= 1 or room < START or room > plan.room_count or room == GOAL then
            return false
        end
    end
    return true
end

-- Checks that the player can never get stuck, whichever keys they pick up or
-- leave behind. That includes when every door locks again behind them.
function plans.is_solvable(plan: Plan): boolean
    if not is_well_formed(plan) then
        return false
    end
    local states, _, before = find_states(make_ways(plan))
    -- Goes back from the goal, and must find every state.
    local found: { number } = {}
    local is_found: { [number]: boolean } = {}
    for _, state in states do
        if state // KEY_SETS == GOAL then
            table.insert(found, state)
            is_found[state] = true
        end
    end
    local head = 1
    while head <= #found do
        for _, state in before[found[head]] do
            if not is_found[state] then
                is_found[state] = true
                table.insert(found, state)
            end
        end
        head += 1
    end
    return #found == #states
end

-- Returns the state after a step, for a player who picks up every key.
local function take_step(ways: Ways, step: Step, keys: number): number
    local room = plans.get_room_after(ways.plan, step)
    return room * KEY_SETS + bit32.bor(keys, ways.keys[room])
end

-- Finds the shortest walk that ends with a wanted step, for a player who picks
-- up every key. Returns nil if there is none.
local function find_walk(ways: Ways, from: number, is_wanted: (Step, number) -> boolean): { Step }?
    local states = { from }
    -- The step that first led to each state, and the state before it.
    local arrivals: { [number]: Step } = { [from] = 0 }
    local before: { [number]: number } = {}
    local head = 1
    while head <= #states do
        local state = states[head]
        local keys = state % KEY_SETS
        for _, step in ways.steps[state // KEY_SETS] do
            if not can_take(ways, step, keys) then
                continue
            end
            local next = take_step(ways, step, keys)
            if is_wanted(step, next) then
                local walk = { step }
                local at = state
                while at ~= from do
                    table.insert(walk, 1, arrivals[at])
                    at = before[at]
                end
                return walk
            end
            if arrivals[next] == nil then
                arrivals[next] = step
                before[next] = state
                table.insert(states, next)
            end
        end
        head += 1
    end
    return nil
end

-- Returns true if a player who picks up every key can still take all the
-- passages that are not in `taken`.
local function can_take_rest(ways: Ways, from: number, taken: { boolean }, left: number): boolean
    local states = { from }
    local seen = { [from] = true }
    local found = {}
    local head = 1
    while head <= #states do
        local state = states[head]
        local keys = state % KEY_SETS
        for _, step in ways.steps[state // KEY_SETS] do
            if not can_take(ways, step, keys) then
                continue
            end
            local index = math.abs(step)
            if not taken[index] and not found[index] then
                found[index] = true
                left -= 1
                if left == 0 then
                    return true
                end
            end
            local next = take_step(ways, step, keys)
            if not seen[next] then
                seen[next] = true
                table.insert(states, next)
            end
        end
        head += 1
    end
    return left == 0
end

-- Finds a walk through a solvable plan that ends at the goal. Also returns
-- true if it takes every passage.
function plans.find_tour(plan: Plan): ({ Step }, boolean)
    local ways = make_ways(plan)
    local taken = table.create(#plan.passages, false)
    local left = #plan.passages
    local tour: { Step } = {}
    local state = START * KEY_SETS + ways.keys[START]
    local function is_untaken(step: Step): boolean
        return not taken[math.abs(step)] and plans.get_room_after(plan, step) ~= GOAL
    end
    -- A drop, for example, may make it impossible to return for another
    -- passage.
    local function can_take_rest_after(step: Step, next: number): boolean
        if not is_untaken(step) then
            return false
        end
        local index = math.abs(step)
        taken[index] = true
        local can = can_take_rest(ways, next, taken, left - 1)
        taken[index] = false
        return can
    end
    local function is_last(step: Step): boolean
        return plans.get_room_after(plan, step) == GOAL
    end
    local is_at_goal = false
    while not is_at_goal do
        local walk = find_walk(ways, state, can_take_rest_after) or find_walk(ways, state, is_untaken)
        if walk == nil then
            walk = find_walk(ways, state, is_last)
            is_at_goal = true
        end
        for _, step in assert(walk, "the plan is not solvable") do
            local index = math.abs(step)
            if not taken[index] then
                taken[index] = true
                left -= 1
            end
            table.insert(tour, step)
            state = take_step(ways, step, state % KEY_SETS)
        end
    end
    return tour, left == 0
end

function plans.make_smallest(): Plan
    return {
        room_count = 2,
        passages = { { from = START, to = GOAL, is_drop = false } },
        keys = {},
        designs = {},
        chests = { GOAL },
        bind_points = {},
        is_goal_lowest = false,
    }
end

local function copy_plan(plan: Plan): Plan
    local passages = {}
    for index, passage in plan.passages do
        passages[index] = table.clone(passage)
    end
    local copy = table.clone(plan)
    copy.passages = passages
    copy.keys = table.clone(plan.keys)
    return copy
end

local function can_add_passage(plan: Plan, room: number): boolean
    local most = if room == START then MAX_PASSAGES_AT_START else MAX_PASSAGES
    return room ~= GOAL and count_passages(plan, room) < most
end

local function is_connected(plan: Plan, a: number, b: number): boolean
    for _, passage in plan.passages do
        if (passage.from == a and passage.to == b) or (passage.from == b and passage.to == a) then
            return true
        end
    end
    return false
end

local function add_room(plan: Plan): number
    plan.room_count += 1
    return plan.room_count
end

local function add_passage(plan: Plan, from: number, to: number, is_drop: boolean?)
    table.insert(plan.passages, { from = from, to = to, is_drop = is_drop == true })
end

local function choose<T>(options: { T }, chance: types.Chance): T
    return options[chance:choose_below(#options) + 1]
end

-- A rule changes the plan, or returns false if it cannot be applied.
type Rule = (plan: Plan, chance: types.Chance, max_rooms: number) -> boolean

-- Puts a room into a passage. A drop stays a drop, before or after the new
-- room. The door stays at the first room.
local function insert_room(plan: Plan, chance: types.Chance): boolean
    local passage = choose(plan.passages, chance)
    local room = add_room(plan)
    local is_drop_first = passage.is_drop and chance:choose_below(2) == 0
    add_passage(plan, room, passage.to, passage.is_drop and not is_drop_first)
    passage.to = room
    passage.is_drop = is_drop_first
    return true
end

local function add_side_room(plan: Plan, chance: types.Chance): boolean
    local rooms = {}
    for room = 1, plan.room_count do
        if can_add_passage(plan, room) then
            table.insert(rooms, room)
        end
    end
    if #rooms == 0 then
        return false
    end
    local from = choose(rooms, chance)
    add_passage(plan, from, add_room(plan))
    return true
end

-- Replaces a passage with two ways around, each through its own room.
local function add_loop(plan: Plan, chance: types.Chance, max_rooms: number): boolean
    local passages: { Passage } = {}
    for _, passage in plan.passages do
        if
            not passage.is_drop
            and passage.lock == nil
            and can_add_passage(plan, passage.from)
            and can_add_passage(plan, passage.to)
        then
            table.insert(passages, passage)
        end
    end
    if #passages == 0 or plan.room_count + 2 > max_rooms then
        return false
    end
    local passage = choose(passages, chance)
    local from, to = passage.from, passage.to
    local first = add_room(plan)
    local second = add_room(plan)
    passage.to = first
    add_passage(plan, first, to)
    add_passage(plan, from, second)
    add_passage(plan, second, to)
    return true
end

-- Leads back towards the start, so it is never a shortcut to the goal.
local function add_drop(plan: Plan, chance: types.Chance): boolean
    local moves = count_moves_to_rooms(plan)
    local pairs_of_rooms: { { number } } = {}
    for from = 1, plan.room_count do
        if moves[from] == nil or not can_add_passage(plan, from) then
            continue
        end
        for to = 1, plan.room_count do
            if
                moves[to]
                and moves[to] < moves[from]
                and can_add_passage(plan, to)
                and not is_connected(plan, from, to)
            then
                table.insert(pairs_of_rooms, { from, to })
            end
        end
    end
    if #pairs_of_rooms == 0 then
        return false
    end
    local chosen = choose(pairs_of_rooms, chance)
    add_passage(plan, chosen[1], chosen[2], true)
    return true
end

-- Finds the passage for the door of a key that lies nowhere yet. Prefers one
-- that the player must take to reach the goal.
local function choose_door(plan: Plan, key: number, chance: types.Chance): Passage?
    local passages: { Passage } = {}
    local blocking: { Passage } = {}
    for _, passage in plan.passages do
        if passage.is_drop or passage.lock then
            continue
        end
        table.insert(passages, passage)
        passage.lock = key
        if count_moves_to_rooms(plan)[GOAL] == nil then
            table.insert(blocking, passage)
        end
        passage.lock = nil
    end
    if #passages == 0 then
        return nil
    end
    return choose(if #blocking > 0 then blocking else passages, chance)
end

-- Finds the rooms for a key, which can be reached without it. Avoids the rooms
-- next to its own door, if possible.
local function find_key_rooms(plan: Plan, door: Passage): { number }
    local moves = count_moves_to_rooms(plan)
    local rooms = {}
    local rooms_away = {}
    for room = 1, plan.room_count do
        if moves[room] and room ~= GOAL then
            table.insert(rooms, room)
            if room ~= door.from and room ~= door.to then
                table.insert(rooms_away, room)
            end
        end
    end
    return if #rooms_away > 0 then rooms_away else rooms
end

local function add_lock(plan: Plan, chance: types.Chance, max_rooms: number): boolean
    if #plan.keys >= math.min(MAX_LOCKS, max_rooms // 4) then
        return false
    end
    -- With its key nowhere, the door stays shut while the passages are tested.
    local key = #plan.keys + 1
    plan.keys[key] = NOWHERE
    local door = choose_door(plan, key, chance)
    if door == nil then
        return false
    end
    door.lock = key
    local rooms = find_key_rooms(plan, door)
    local hosts: { number } = {}
    local dead_ends: { number } = {}
    for _, room in rooms do
        if can_add_passage(plan, room) then
            table.insert(hosts, room)
        end
        if room ~= START and count_passages(plan, room) == 1 then
            table.insert(dead_ends, room)
        end
    end
    if #hosts > 0 and plan.room_count < max_rooms and chance:choose_below(2) == 0 then
        local from = choose(hosts, chance)
        plan.keys[key] = add_room(plan)
        add_passage(plan, from, plan.keys[key])
    else
        plan.keys[key] = choose(if #dead_ends > 0 then dead_ends else rooms, chance)
    end
    return true
end

-- Each is as likely as the number of times it is in the list.
local RULES: { Rule } = {
    insert_room,
    insert_room,
    insert_room,
    add_side_room,
    add_side_room,
    add_loop,
    add_drop,
    add_drop,
    add_lock,
    add_lock,
}

-- Returns the goal, and each dead end without a key.
local function find_chest_rooms(plan: Plan): { number }
    local found = {}
    for room = START + 1, plan.room_count do
        if count_passages(plan, room) == 1 and not table.find(plan.keys, room) then
            table.insert(found, room)
        end
    end
    return found
end

-- Undoes a rule if the plan is not solvable any more, or has no complete tour.
-- This always ends, because insert_room always works.
function plans.make(chance: types.Chance, max_rooms: number): Plan
    local plan = plans.make_smallest()
    local third = max_rooms // 3
    local rules_left = third + chance:choose_below(third + 1)
    while rules_left > 0 and plan.room_count < max_rooms do
        local changed = copy_plan(plan)
        local rule = choose(RULES, chance)
        if rule(changed, chance, max_rooms) and plans.is_solvable(changed) then
            local _, is_complete = plans.find_tour(changed)
            if is_complete then
                plan = changed
                rules_left -= 1
            end
        end
    end
    plan.chests = find_chest_rooms(plan)
    return plan
end

return plans
