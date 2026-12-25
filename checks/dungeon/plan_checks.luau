-- Checks the plans of dungeons. Returns a list of what should be true, each
-- with whether it is.

local crypt = require("./crypt")
local plans = require("./plan")

-- Makes simple random numbers (Park and Miller's method), which are good enough
-- to vary plans.
local function make_chance(seed)
    local state = seed * 7919
    return {
        choose_below = function(_, count)
            state = state * 48271 % 2147483647
            return state // 7 % count
        end,
    }
end

local START, GOAL = plans.START, plans.GOAL

local results = {}
local function expect(ok, what)
    table.insert(results, { ok = ok, what = what })
end

local function open(from, to, lock)
    return { from = from, to = to, is_drop = false, lock = lock }
end

local function drop(from, to, lock)
    return { from = from, to = to, is_drop = true, lock = lock }
end

local function open_from_inside(from, to)
    return { from = from, to = to, is_drop = false, is_barred = true }
end

local function make_plan(room_count, passages, keys)
    return { room_count = room_count, passages = passages, keys = keys or {} }
end

-- Returns true if the plan is solvable and its tour takes every passage, never
-- goes up a drop or into a door without its key, and ends at the goal.
local function has_full_tour(plan)
    if not plans.is_solvable(plan) then
        return false
    end
    local tour, is_complete = plans.find_tour(plan)
    local at = START
    local held, taken = {}, {}
    local function take_keys()
        for key, room in plan.keys do
            held[key] = held[key] or room == at
        end
    end
    take_keys()
    for _, step in tour do
        local passage = plan.passages[math.abs(step)]
        if
            plans.get_room_before(plan, step) ~= at
            or at == GOAL
            or (step < 0 and (passage.is_drop or passage.is_barred))
            or (step > 0 and passage.lock and not held[passage.lock])
        then
            return false
        end
        taken[passage] = true
        at = plans.get_room_after(plan, step)
        take_keys()
    end
    for _, passage in plan.passages do
        if not taken[passage] then
            return false
        end
    end
    return at == GOAL and is_complete
end

local function check_small_plans()
    expect(has_full_tour(plans.make_smallest()), "the smallest plan is solvable")
    expect(
        has_full_tour(make_plan(2, { drop(START, GOAL) })),
        "a plan with a drop as its only way is solvable, since nobody has to go back"
    )
    expect(
        not plans.is_solvable(make_plan(3, { drop(3, START), open(3, GOAL) })),
        "a plan with an unreachable goal is not solvable"
    )
    expect(
        not plans.is_solvable(make_plan(3, { open(START, GOAL), drop(START, 3) })),
        "a plan with a room that has no way to the goal is not solvable"
    )
    expect(
        not plans.is_solvable(make_plan(3, { open(START, GOAL), open(GOAL, 3) })),
        "a plan with a way out of its goal room is not solvable"
    )
end

-- A locked door is the only way on after a drop. With the key above the drop,
-- a player could be stuck below.
local function check_locks()
    local function make_keyed(key_room)
        return make_plan(4, { open(START, 3), drop(3, 4), open(4, GOAL, 1) }, { key_room })
    end
    expect(has_full_tour(make_keyed(4)), "a plan with a key and its door after a drop is solvable")
    expect(not plans.is_solvable(make_keyed(3)), "a plan with the key left above the drop is not solvable")
    -- The key is below the drop and a side room above it, so a tour must visit
    -- the side room first.
    local aside = make_plan(5, { open(START, 3), drop(3, 4), open(3, 4, 1), open(3, 5), open(4, GOAL) }, { 4 })
    expect(has_full_tour(aside), "a tour does not take a drop before the other ways above it are done")
    expect(
        has_full_tour(make_plan(4, { open(START, 3), open(3, 4), open(4, GOAL, 1) }, { 3 })),
        "a plan with the key above a passage that leads back up is solvable"
    )
    -- The only way to the key leads through its door from behind.
    local behind = { open(START, 3), open(3, 5, 1), open(START, 4), open(4, 5), open(3, GOAL) }
    expect(has_full_tour(make_plan(5, behind, { 5 })), "a door opens from behind without its key")
    local ahead = { open(START, 3, 1), open(3, 4), open(3, GOAL) }
    expect(not plans.is_solvable(make_plan(4, ahead, { 4 })), "a door does not open from the front without its key")
    expect(not plans.is_solvable(make_keyed(GOAL)), "a plan with a key behind its own door is not solvable")
    expect(
        not plans.is_solvable(make_plan(4, { open(START, 3, 1), open(3, 4), open(4, GOAL, 1) }, { 3 })),
        "a plan with two doors for one key is not solvable"
    )
    expect(
        not plans.is_solvable(make_plan(4, { open(START, 3), drop(3, 4, 1), open(4, GOAL) }, { 3 })),
        "a plan with a door on a drop is not solvable"
    )
    local tunnel = { open(START, 3), open(3, 4), open_from_inside(4, START), open(4, GOAL) }
    expect(has_full_tour(make_plan(4, tunnel)), "a barred door opens from its passage")
    local shut = { open(START, 3), open_from_inside(4, START), open(4, 5), open(5, GOAL) }
    expect(not plans.is_solvable(make_plan(5, shut)), "a barred door does not open from its room")
    expect(has_full_tour(crypt.make_plan()), "a crypt is solvable")
end

-- Each lock needs one door, on an open passage, and a key outside the goal.
local function has_valid_locks(plan)
    for key, room in plan.keys do
        local doors = 0
        for _, passage in plan.passages do
            doors += if passage.lock == key and not passage.is_drop then 1 else 0
        end
        if doors ~= 1 or room < START or room > plan.room_count or room == GOAL then
            return false
        end
    end
    return #plan.keys <= plans.MAX_LOCKS
end

local function has_valid_passages(plan)
    local counts = table.create(plan.room_count, 0)
    for _, passage in plan.passages do
        counts[passage.from] += 1
        counts[passage.to] += 1
        if passage.from == GOAL then
            return false
        end
    end
    for room, count in counts do
        local most = if room == START then 2 elseif room == GOAL then 1 else 3
        if count < 1 or count > most then
            return false
        end
    end
    return true
end

local function describe(plan)
    local words = { tostring(plan.room_count) }
    for _, passage in plan.passages do
        table.insert(words, `{passage.from}-{passage.to}{if passage.is_drop then "d" else ""}{passage.lock or ""}`)
    end
    return table.concat(words, " ") .. " " .. table.concat(plan.keys, " ")
end

local function check_made_plans()
    local toured, sized, linked, locked, repeats = true, true, true, true, true
    local with_drops, with_locks, different = 0, 0, 0
    local seen = {}
    for seed = 1, 100 do
        local plan = plans.make(make_chance(seed), 12)
        toured = toured and has_full_tour(plan)
        sized = sized and plan.room_count >= 3 and plan.room_count <= 12
        linked = linked and has_valid_passages(plan)
        locked = locked and has_valid_locks(plan)
        local text = describe(plan)
        repeats = repeats and text == describe(plans.make(make_chance(seed), 12))
        with_drops += if string.find(text, "d", 1, true) then 1 else 0
        with_locks += if #plan.keys > 0 then 1 else 0
        different += if seen[text] then 0 else 1
        seen[text] = true
    end
    expect(toured, "every plan has a tour, with the key for each door, that ends at the goal")
    expect(sized, "every plan has three to twelve rooms")
    expect(linked, "no room of a plan has too many passages, and the goal has only one way in")
    expect(locked, "every lock has one door on an open passage, and a key in a room")
    expect(repeats, "a seed always gives the same plan")
    expect(with_drops > 20 and with_drops < 100, "some plans have a drop, and some do not")
    expect(with_locks > 20 and with_locks < 100, "some plans have a locked door, and some do not")
    expect(different > 80, "different seeds give different plans")
end

-- In a bigger plan, a drop more often leaves a needed key behind.
local function check_bigger_plans()
    local toured = true
    for _, rooms in { 18, 24 } do
        for seed = 1, 200 do
            local plan = plans.make(make_chance(seed), rooms)
            toured = toured and has_full_tour(plan) and plan.room_count <= rooms
        end
    end
    expect(toured, "larger plans, of up to eighteen and twenty-four rooms, have a tour too")
end

return function()
    check_small_plans()
    check_locks()
    check_made_plans()
    check_bigger_plans()
    return results
end
