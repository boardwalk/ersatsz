-- Tells the host when a character enters a site's dungeon, and when one leaves by its
-- exit.

local types = require("@sim")

type Site = {
    site: number,
    -- The size of the envelope, in metres.
    size: vector,
    -- The exit's position, from this object.
    exit: vector,
}

local EXIT_RADIUS = 3 -- metres

local site: types.Kind<Site> = {
    step = function(self, sim)
        -- Holds a value for each character that is inside.
        local values: any = self
        local reach = math.max(vector.magnitude(self.size), vector.magnitude(self.exit) + EXIT_RADIUS)
        for _, other in sim:find_near(self, reach) do
            if other.kind ~= "character" then
                continue
            end
            local name = `inside {other}`
            local offset = sim:get_offset(self, other)
            local is_inside = vector.clamp(offset, vector.zero, self.size) == offset
            if is_inside and not values[name] then
                values[name] = true
                sim:send_to_world("site_entered", { site = self.site, character = other })
            elseif not is_inside and values[name] then
                values[name] = nil
                if vector.magnitude(offset - self.exit) <= EXIT_RADIUS then
                    sim:send_to_world("site_finished", { site = self.site, character = other })
                end
            end
        end
    end,
}

return site
