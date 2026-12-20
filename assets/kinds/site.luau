-- A site: where a dungeon has been put on the land. It lies at the lowest
-- corner of the dungeon's envelope, and carries the site's number, how big
-- the envelope is, and how far off its way out leads, each in metres.
--
-- When a character goes into the dungeon, it asks the world for one more
-- site further along that character's way; and when one that was in it
-- is put at its way out, as its portal puts them, it tells the world that
-- character has been through it.
--
--   site     the site's number
--   size     the envelope, in metres, from where this lies
--   out      where the way out leads, from where this lies
--   within   the characters that were in the dungeon last tick, as their
--            ids with commas between

local AT_WAY_OUT = 3 -- metres, seen from above

local function inside(to, size)
    return to.x >= 0 and to.x < size.x and to.y >= 0 and to.y < size.y and to.z >= 0 and to.z < size.z
end

local function listed(list, id)
    return list ~= nil and string.find("," .. list .. ",", "," .. id .. ",", 1, true) ~= nil
end

return {
    step = function(self, sim)
        local size, out = self.size, self.out
        local was = self.within
        local now = nil
        -- Far enough to see anyone in the dungeon or at its way out.
        local reach = math.max(vector.magnitude(size), vector.magnitude(out) + AT_WAY_OUT)
        for _, other in sim:near(self, reach) do
            if other.kind == "character" then
                local to = sim:toward(self, other)
                local id = tostring(other)
                if inside(to, size) then
                    now = if now then now .. "," .. id else id
                    if not listed(was, id) then
                        sim:world("place", { kind = "site", along = other, after = self.site })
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
