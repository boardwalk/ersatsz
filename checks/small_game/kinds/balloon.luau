-- A body that swells and shrinks, and pushes whoever stands beside it.

local types = require("@sim")

type Balloon = { radius: number?, shrinks: boolean? }

local balloon: types.Kind<Balloon> = {
    step = function(self, _sim)
        local radius = self.radius or 0.2
        if radius >= 1 then
            self.shrinks = true
        elseif radius <= 0.2 then
            self.shrinks = false
        end
        self.radius = radius + (if self.shrinks then -0.05 else 0.05)
    end,
    get_body = function(self)
        local radius = self.radius or 0.2
        local middle = vector.create(0, radius, 0)
        return { shape = "capsule", from = middle, to = middle, radius = radius }
    end,
}

return balloon
