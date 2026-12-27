-- Brings a place. Tells the host when a character enters its dungeon, and when one leaves
-- by its exit.

local types = require("@sim")

type Tower = {
    -- The lowest corner of the envelope and the exit, both from here, and its size.
    inside_from: vector,
    inside_size: vector,
    exit: vector,
}

local EXIT_RADIUS = 3 -- metres

local tower: types.Kind<Tower> = {
    step = function(self, sim)
        -- Holds a value for each character that is inside.
        local values: any = self
        local reach = math.max(vector.magnitude(self.inside_from + self.inside_size), vector.magnitude(self.exit) + EXIT_RADIUS)
        for _, other in sim:find_near(self, reach) do
            if other.kind ~= "character" then
                continue
            end
            local name = `inside {other}`
            local offset = sim:get_offset(self, other)
            local from_corner = offset - self.inside_from
            local is_inside = vector.clamp(from_corner, vector.zero, self.inside_size) == from_corner
            if is_inside and not values[name] then
                values[name] = true
                sim:send_to_world("place_entered", { character = other })
            elseif not is_inside and values[name] then
                values[name] = nil
                if vector.magnitude(offset - self.exit) <= EXIT_RADIUS then
                    sim:send_to_world("place_finished", { character = other })
                end
            end
        end
    end,
}

return tower
