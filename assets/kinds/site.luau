-- A site: where a dungeon has been put on the land. It lies at the lowest
-- corner of the dungeon's envelope, and carries the site's number, how big
-- the envelope is, and how far off its way out leads, each in metres.
--
-- It tells the world when a character goes into the dungeon, and when one
-- that was in it is put at its way out, as its portal puts them, that they
-- have been through it. What comes of either is not its business.

local types = require("@sim")

type Site = {
    -- The site's number.
    site: number,
    -- The envelope, in metres, from where this lies.
    size: vector,
    -- Where the way out leads, from where this lies.
    out: vector,
    -- The characters that were in the dungeon last tick, as their ids with
    -- commas between.
    within: string?,
}

local AT_WAY_OUT = 3 -- metres, seen from above

local function inside(to: vector, size: vector): boolean
    return to.x >= 0 and to.x < size.x and to.y >= 0 and to.y < size.y and to.z >= 0 and to.z < size.z
end

local function listed(list: string?, id: string): boolean
    return list ~= nil and string.find("," .. list .. ",", "," .. id .. ",", 1, true) ~= nil
end

local site: types.Kind<Site> = {
    step = function(self, sim)
        local size, out = self.size, self.out
        local was = self.within
        local now: string? = nil
        -- Far enough to see anyone in the dungeon or at its way out.
        local reach = math.max(vector.magnitude(size), vector.magnitude(out) + AT_WAY_OUT)
        for _, other in sim:near(self, reach) do
            if other.kind == "character" then
                local to = sim:toward(self, other)
                local id = tostring(other)
                if inside(to, size) then
                    now = if now then now .. "," .. id else id
                    if not listed(was, id) then
                        sim:world("inside", { site = self.site, who = other })
                    end
                elseif listed(was, id) then
                    local off = to - out
                    if math.sqrt(off.x * off.x + off.z * off.z) <= AT_WAY_OUT then
                        sim:world("through", { site = self.site, who = other })
                    end
                end
            end
        end
        if now ~= was then
            self.within = now
        end
    end,
}

return site
