-- The plans that a dungeon can have. To add one, add it here and to assets/planner.luau.

local crypt = require("@game/dungeon/crypt")
local lattice = require("@game/dungeon/lattice")
local planned = require("@game/dungeon/planned")
local plans = require("@game/dungeon/plan")
local types = require("@dungeon")

export type Kind = {
    name: string,
    -- The usual size of its envelope: columns east, floors, and columns south.
    shape: vector,
    -- Returns nil if no attempt works out.
    generate: (request: types.Request) -> types.Level?,
}

-- Plans have fewer rooms each time, down to three. The ones after these are all
-- the smallest plan.
local RANDOM_PLANS = 8

-- Allows one room for every five places, at two floors to a place.
local function get_max_rooms(request: types.Request): number
    local size = lattice.get_spot(request.size)
    return math.clamp(size.x * size.z * (size.y // 2) // 5, 2, 24)
end

local function make_random_plan(request: types.Request, failed: number): plans.Plan
    if failed >= RANDOM_PLANS then
        return plans.make_smallest()
    end
    local max_rooms = get_max_rooms(request)
    local min_rooms = math.min(max_rooms, 3)
    local fewer = (max_rooms - min_rooms) * failed // (RANDOM_PLANS - 1)
    return plans.make(request:make_chance(failed), max_rooms - fewer)
end

local kinds: { Kind } = {
    -- Small, and without a reason to be there.
    {
        name = "random",
        shape = vector.create(4, 8, 4),
        generate = function(request)
            return planned.generate(request, make_random_plan)
        end,
    },
    {
        name = "crypt",
        shape = vector.create(6, 12, 6),
        generate = function(request)
            return planned.generate(request, crypt.make_plan)
        end,
    },
}

return kinds
