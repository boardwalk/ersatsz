-- Makes dungeons from a plan of rooms and passages. Tries layouts until one fits.

local lattice = require("@game/dungeon/lattice")
local layouts = require("@game/dungeon/layout")
local levels = require("@game/dungeon/level")
local plans = require("@game/dungeon/plan")
local types = require("@dungeon")

local planned = {}

-- Each plan gets this many attempts at a layout.
local LAYOUTS = 24
local MAX_ATTEMPTS = 72 * LAYOUTS

-- The number of the first random stream for layouts. Plans use the ones from 0.
local LAYOUT_STREAMS = 0x100000000

-- Returns the plan to try after `failed` others had no layout.
export type MakePlan = (request: types.Request, failed: number) -> plans.Plan

function planned.generate(request: types.Request, make_plan: MakePlan): types.Level?
    local size = lattice.get_spot(request.size)
    local plan = make_plan(request, request.first_attempt // LAYOUTS)
    for attempt = request.first_attempt, MAX_ATTEMPTS - 1 do
        if attempt > request.first_attempt and attempt % LAYOUTS == 0 then
            plan = make_plan(request, attempt // LAYOUTS)
        end
        local chance = request:make_chance(LAYOUT_STREAMS + attempt)
        local layout = layouts.find(plan, size, lattice.get_spot(request.entrance), chance)
        if layout then
            return levels.make(plan, layout, request.entrance, attempt, chance)
        end
    end
    return nil
end

return planned
