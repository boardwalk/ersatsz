-- A one-way doorway to somewhere else, which can be turned in any way. The way through is
-- forward, from either side. The engine moves whatever goes through it, and draws it with a
-- view of the other side.

local types = require("@sim")

type Portal = {
    -- The middle of the other side's foot, as its own position is of this side's.
    leads_to: types.Position,
    -- The orientation of the other side. Whatever goes through turns by the difference.
    -- Without this, there is none.
    exit_orientation: types.Orientation?,
}

local portal: types.Kind<Portal> = {
    get_look = function()
        return {}
    end,
}

return portal
