-- A baddie. It follows the nearest character within sight, but does no harm.
-- Landing on its head destroys it.

local types = require("@sim")

local SIGHT = 12 -- metres
local SPEED = 3 -- metres a second
local CLOSE = 1.2 -- metres

local function get_ground_distance(to: vector): number
    return math.sqrt(to.x * to.x + to.z * to.z)
end

local baddie: types.Kind = {
    step = function(self, sim)
        local nearest: vector? -- the offset to the nearest character
        for _, other in sim:find_near(self, SIGHT) do
            if other.kind == "character" then
                local to = sim:get_offset(self, other)
                -- On its head or about to land there, and not rising.
                if get_ground_distance(to) < 0.5 and to.y > 1.2 and to.y < 2.0 and other.velocity.y <= 0 then
                    sim:destroy(self)
                    return
                end
                if not nearest or get_ground_distance(to) < get_ground_distance(nearest) then
                    nearest = to
                end
            end
        end
        if nearest and get_ground_distance(nearest) > CLOSE then
            local distance = get_ground_distance(nearest)
            self:go(vector.create(nearest.x / distance * SPEED, 0, nearest.z / distance * SPEED))
        end
    end,
}

return baddie
