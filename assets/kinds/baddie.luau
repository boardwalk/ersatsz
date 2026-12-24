-- A baddie. It follows the nearest character within sight, but does no harm.
-- Landing on its head destroys it, and so does hurting it.

local types = require("@sim")
local movement = require("./shared/movement")

local SIGHT = 12 -- metres
local SPEED = 3 -- metres a second
local CLOSE = 1.2 -- metres

local function get_ground_distance(to: vector): number
    return math.sqrt(to.x * to.x + to.z * to.z)
end

local baddie: types.Kind<movement.Moving> = {
    step = function(self, sim)
        for _, message in sim:get_messages(self) do
            if message.what == "hurt" then
                sim:destroy(self)
                return
            end
        end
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
        local push = vector.create(0, 0, 0)
        if nearest and get_ground_distance(nearest) > CLOSE then
            local pace = SPEED / movement.RUN_SPEED / get_ground_distance(nearest)
            push = vector.create(nearest.x * pace, 0, nearest.z * pace)
        end
        movement.step(self, sim, { push = push, jump = false, jump_pressed = false, down = false })
    end,
}

return baddie
