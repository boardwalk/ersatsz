-- The bottom of an endless pit: black, and deadly to everything that falls in. It
-- leaves no bodies, except for characters, which go back to their bind place.
-- Its place is the middle of its floor.

local types = require("@sim")
local health = require("./shared/health")

type Pit = {
    -- In metres.
    size: vector,
}

local BLACK = vector.create(0, 0, 0)

local pit: types.Kind<Pit> = {
    step = function(self, sim)
        local half = self.size / 2
        for _, other in sim:find_near(self, vector.magnitude(self.size)) do
            local to = sim:get_offset(self, other)
            if
                other.health
                and not other.flying
                and (other.kind ~= "character" or not health.is_dead(other))
                and math.abs(to.x) <= half.x
                and math.abs(to.z) <= half.z
                and to.y >= 0
                and to.y <= self.size.y
            then
                sim:send(other, "hurt", { damage = other.health, leaves_no_body = true })
            end
        end
    end,
    get_look = function(self)
        local middle = vector.create(0, self.size.y / 2, 0)
        return { { shape = "box", size = self.size, middle = middle, color = BLACK } }
    end,
}

return pit
