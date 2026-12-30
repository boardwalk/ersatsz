-- Something heavy that the physics engine moves: a ball if it has a radius, and otherwise a
-- box. It remembers the hardest push that it got from another object.

local types = require("@sim")

type Block = {
    radius: number?,
    size: vector?,
    mass: number?,
    pushed: number?,
}

local COLOR = vector.create(0.6, 0.6, 0.7)
local SIZE = vector.create(1, 1, 1)

local block: types.Kind<Block> = {
    step = function(self, sim)
        if not sim:has_body(self) then
            return
        end
        for _, contact in sim:get_contacts(self) do
            local strength = vector.magnitude(contact.impulse)
            if contact.object and strength > (self.pushed or 0) then
                self.pushed = strength
            end
        end
    end,
    get_body = function(self)
        local mass = self.mass or 50
        if self.radius then
            return { shape = "sphere", radius = self.radius, motion = "dynamic", mass = mass }
        end
        return { shape = "box", size = self.size or SIZE, motion = "dynamic", mass = mass }
    end,
    get_look = function(self)
        if self.radius then
            return { { shape = "sphere", radius = self.radius, color = COLOR } }
        end
        return { { shape = "box", size = self.size or SIZE, color = COLOR } }
    end,
}

return block
