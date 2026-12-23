-- A site with a dungeon. It lies at the lowest corner of the dungeon's
-- envelope, and tells the host when a character enters the dungeon and when
-- one leaves by its exit.

local types = require("@sim")

type Site = {
    -- The site's number.
    site: number,
    -- The size of the envelope, in metres.
    size: vector,
    -- The exit's position, from this object.
    exit: vector,
    -- The ids of the characters inside last tick, separated by commas.
    characters_inside: string?,
}

local EXIT_RADIUS = 3 -- metres, seen from above

local function is_inside(offset: vector, size: vector): boolean
    return offset.x >= 0
        and offset.x < size.x
        and offset.y >= 0
        and offset.y < size.y
        and offset.z >= 0
        and offset.z < size.z
end

local function is_listed(list: string?, id: string): boolean
    return list ~= nil and string.find("," .. list .. ",", "," .. id .. ",", 1, true) ~= nil
end

local site: types.Kind<Site> = {
    step = function(self, sim)
        local size, exit = self.size, self.exit
        local before = self.characters_inside
        local now: string? = nil
        -- Far enough to see everyone in the dungeon and at its exit.
        local reach = math.max(vector.magnitude(size), vector.magnitude(exit) + EXIT_RADIUS)
        for _, other in sim:find_near(self, reach) do
            if other.kind == "character" then
                local offset = sim:get_offset(self, other)
                local id = tostring(other)
                if is_inside(offset, size) then
                    now = if now then now .. "," .. id else id
                    if not is_listed(before, id) then
                        sim:send_to_world("site_entered", { site = self.site, character = other })
                    end
                elseif is_listed(before, id) then
                    local from_exit = offset - exit
                    if math.sqrt(from_exit.x * from_exit.x + from_exit.z * from_exit.z) <= EXIT_RADIUS then
                        sim:send_to_world("site_finished", { site = self.site, character = other })
                    end
                end
            end
        end
        if now ~= before then
            self.characters_inside = now
        end
    end,
}

return site
