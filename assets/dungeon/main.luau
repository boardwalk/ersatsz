-- Makes a dungeon inside a box of the world, its envelope. The same request
-- must always give the same dungeon, because only the request is saved and sent.
-- docs/dungeons.md explains how it works.

local lattice = require("./lattice")
local layouts = require("./layout")
local levels = require("./level")
local plans = require("./plan")
local rooms = require("./rooms")
local types = require("@dungeon")

-- Each plan gets this many attempts at a layout.
local LAYOUTS = 24
-- Later plans have fewer rooms, down to three. The ones after these are all the
-- smallest plan.
local RANDOM_PLANS = 8
local MAX_ATTEMPTS = (RANDOM_PLANS + 64) * LAYOUTS

-- The number of the first random stream for layouts. Plans use the ones from 0.
local LAYOUT_STREAMS = 0x100000000

-- Allows one room for every five places, at two floors to a place.
local function get_max_rooms(size: vector): number
    return math.clamp(size.x * size.z * (size.y // 2) // 5, 2, 24)
end

local function make_plan(request: types.Request, index: number, max_rooms: number): plans.Plan
    if index >= RANDOM_PLANS then
        return plans.make_smallest()
    end
    local min_rooms = math.min(max_rooms, 3)
    local fewer = (max_rooms - min_rooms) * index // (RANDOM_PLANS - 1)
    return plans.make(request:make_chance(index), max_rooms - fewer)
end

local generator: types.Generator = {
    generate = function(request)
        local size = lattice.get_spot(request.size)
        local max_rooms = get_max_rooms(size)
        local plan = make_plan(request, request.first_attempt // LAYOUTS, max_rooms)
        for attempt = request.first_attempt, MAX_ATTEMPTS - 1 do
            if attempt > request.first_attempt and attempt % LAYOUTS == 0 then
                plan = make_plan(request, attempt // LAYOUTS, max_rooms)
            end
            local chance = request:make_chance(LAYOUT_STREAMS + attempt)
            local layout = layouts.find(plan, size, lattice.get_spot(request.entrance), chance)
            if layout then
                return levels.make(plan, layout, request.entrance, attempt, chance)
            end
        end
        return nil
    end,

    make_samples = function()
        local samples = {}
        for index, rotations in rooms.DESIGNS do
            samples[index] = levels.make_sample(rotations[1])
        end
        return samples
    end,
}

return generator
