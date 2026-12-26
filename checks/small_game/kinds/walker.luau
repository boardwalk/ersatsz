-- A body that walks east and west by itself, and turns round at a wall. It counts the
-- bodies that its hit shape touches.

local types = require("@sim")

type Walker = {
    -- True, for a body.
    walks: boolean,
    facing: vector?,
    hits: number?,
    hit_from: vector?,
    hit_to: vector?,
    hit_radius: number?,
}

local EAST = vector.create(1, 0, 0)
local MIDDLE = vector.create(0, 0.8, 0)

local walker: types.Kind<Walker> = {
    step = function(self, sim)
        local place = sim:get_place(self)
        if not sim:has_body(self) or not place then
            return
        end
        local facing: vector = self.facing or EAST
        if sim:measure_clear(self, sim:add_offset(place, MIDDLE), facing, 0.2) < 1 then
            facing = -facing
        end
        self.facing = facing
        self.hit_from = MIDDLE
        self.hit_to = MIDDLE + facing
        self.hit_radius = 0.3
        local hits = #sim:find_hits(self)
        if hits > 0 then
            self.hits = (self.hits or 0) + hits
        end
        local velocity = facing * 3 - vector.create(0, 5, 0)
        sim:move(self, velocity, 28, 0.5)
        sim:set_velocity(self, velocity)
    end,
}

return walker
