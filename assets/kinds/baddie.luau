-- A baddie: it goes after the nearest character that comes within sight
-- of it, and stops when it has come up to them. It does them no harm. One
-- that is landed on is gone.

local types = require("@sim")

local SIGHT = 12 -- metres
local SPEED = 3 -- metres a second
local CLOSE = 1.2 -- metres: near enough

-- How far off something is over the ground.
local function flat(to: vector): number
    return math.sqrt(to.x * to.x + to.z * to.z)
end

local baddie: types.Kind = {
    step = function(self, sim)
        local off: vector? -- to the nearest
        for _, other in sim:near(self, SIGHT) do
            if other.kind == "character" then
                local to = sim:toward(self, other)
                -- On its head, or just about to be, and not going up.
                if flat(to) < 0.5 and to.y > 1.2 and to.y < 2.0 and other.velocity.y <= 0 then
                    sim:destroy(self)
                    return
                end
                if not off or flat(to) < flat(off) then
                    off = to
                end
            end
        end
        if off and flat(off) > CLOSE then
            local along = flat(off)
            self:go(vector.create(off.x / along * SPEED, 0, off.z / along * SPEED))
        end
    end,
}

return baddie
