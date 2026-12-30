-- A one-way doorway to somewhere else. The way through is forward, along the ground. The
-- engine moves whatever goes through it,
-- and draws it with a view of the other side.

local types = require("@sim")

type Portal = {
    -- Goes through the middle of the other side's foot, as its own position does.
    leads_to: types.Position,
    -- Turns whatever goes through it, in radians from east towards south.
    turn: number?,
}

local portal: types.Kind<Portal> = {
    get_look = function()
        return {}
    end,
}

return portal
