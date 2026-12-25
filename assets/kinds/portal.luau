-- A one-way doorway to somewhere else. The engine moves whatever goes through it,
-- and draws it with a view of the other side.

local types = require("@sim")

type Portal = {
    -- Goes through the middle of the other side's foot, as its own place does.
    leads_to: types.Place,
    -- The way through the doorway: along one of the grid's directions.
    facing: vector,
    -- Turns whatever goes through it, from east towards south.
    quarter_turns: number?,
}

local portal: types.Kind<Portal> = {
    get_look = function()
        return {}
    end,
}

return portal
