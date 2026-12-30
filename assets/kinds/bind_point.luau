-- A resting place. A character that uses it goes back to where it stood then when
-- its health runs out.

local types = require("@sim")
local bodies = require("@game/kinds/shared/bodies")
local looks = require("@game/kinds/shared/looks")

type BindPoint = {
    -- Its size in metres.
    size: vector,
}

local COLOR = vector.create(0.20, 0.70, 0.66)

local bind_point: types.Kind<BindPoint> = {
    use = function(_self, sim, who)
        sim:send(who, "bind")
    end,
    get_body = function(self)
        return bodies.make_box(self.size)
    end,
    get_look = function(self)
        return looks.make_box(self.size, COLOR)
    end,
}

return bind_point
