-- A resting place. A character that uses it goes back to where it stood then when
-- its health runs out.

local types = require("@sim")

type BindPoint = {
    -- Its size in metres.
    box: vector,
}

local bind_point: types.Kind<BindPoint> = {
    used = function(_self, sim, who)
        sim:send(who, "bind")
    end,
}

return bind_point
