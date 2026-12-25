-- Makes a dungeon inside a box of the world, its envelope. The same request
-- must always give the same dungeon, because only the request is saved and sent.
-- docs/dungeons.md explains how it works.

local kinds = require("./kinds")
local lattice = require("./lattice")
local layouts = require("./layout")
local levels = require("./level")
local rooms = require("./rooms")
local types = require("@dungeon")

-- Each plan gets this many attempts at a layout.
local LAYOUTS = 24
local MAX_ATTEMPTS = 72 * LAYOUTS

-- The number of the first random stream for layouts. Plans use the ones from 0.
local LAYOUT_STREAMS = 0x100000000

local function find_kind(name: string): kinds.Kind
    for _, kind in kinds do
        if kind.name == name then
            return kind
        end
    end
    error(`there is no kind of dungeon named {name}`)
end

local generator: types.Generator = {
    kinds = kinds,

    generate = function(request)
        local kind = find_kind(request.kind)
        local size = lattice.get_spot(request.size)
        local plan = kind.make_plan(request, request.first_attempt // LAYOUTS)
        for attempt = request.first_attempt, MAX_ATTEMPTS - 1 do
            if attempt > request.first_attempt and attempt % LAYOUTS == 0 then
                plan = kind.make_plan(request, attempt // LAYOUTS)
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
