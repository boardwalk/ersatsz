-- Flies on without a body until something is in its way, and is gone then.

local types = require("@sim")

type Arrow = {
    -- Metres a second.
    motion: vector,
    -- True, for the ground that it may hit.
    needs_ground: boolean,
}

local arrow: types.Kind<Arrow> = {
    step = function(self, sim)
        local position = sim:get_position(self)
        if not position or not sim:has_ground(self) then
            return
        end
        local offset = self.motion * sim.turn_seconds
        if sim:find_path_hit(self, position, offset, 0.1, 0.2) then
            sim:destroy(self)
        else
            sim:give(self, sim:add_offset(position, offset))
        end
    end,
}

return arrow
