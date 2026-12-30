-- A body that walks east and west by itself, and turns round at a wall. It counts the
-- bodies that a hit shape in front of it touches.

local types = require("@sim")

type Walker = {
    hits: number?,
}

local MIDDLE = vector.create(0, 0.8, 0)
local BODY: types.Body = {
    shape = "capsule",
    from = vector.create(0, 0.35, 0),
    to = vector.create(0, 1.25, 0),
    radius = 0.35,
    motion = "dynamic",
    mass = 80,
    friction = 0,
    locks_rotation = true,
}

local walker: types.Kind<Walker> = {
    step = function(self, sim)
        local position = sim:get_position(self)
        if not sim:has_body(self) or not position then
            return
        end
        local facing = self.forward
        if sim:measure_clear(self, sim:add_offset(position, MIDDLE), facing, 0.2) < 1 then
            facing = -facing
            sim:set_orientation(self, sim:make_orientation_along(facing))
        end
        local hits = #sim:find_hits(self, MIDDLE, MIDDLE + facing, 0.3)
        if hits > 0 then
            self.hits = (self.hits or 0) + hits
        end
        sim:set_velocity(self, facing * 3 + vector.create(0, self.velocity.y, 0))
    end,
    get_body = function()
        return BODY
    end,
}

return walker
