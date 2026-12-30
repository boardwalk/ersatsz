-- A wall that is in the way until someone uses it who has a ball, which it takes.

local types = require("@sim")

-- From its corner, in metres.
local REACH = 6

type Gate = {
    -- Its size in metres.
    size: vector,
}

local gate: types.Kind<Gate> = {
    use = function(self, sim, who)
        for _, held in sim:get_held(who) do
            if held.kind == "ball" then
                sim:destroy(held)
                sim:destroy(self)
                return
            end
        end
    end,
    get_use_reach = function()
        return REACH
    end,
    get_body = function(self)
        return { shape = "box", size = self.size, middle = self.size / 2 }
    end,
    get_look = function(self)
        return { { shape = "box", size = self.size, middle = self.size / 2, color = vector.create(0.5, 0.4, 0.3) } }
    end,
}

return gate
