-- A door, shut and solid: it is gone when one who holds its key comes up
-- to it.
--
--   box    how big it is, in metres, from where this lies
--   lock   which lock it has, of those of its site
--   site   the site's number, if it is of one

local REACH = 0.7 -- metres, from any side of it

local function holds_key(self, sim, who)
    for _, object in sim:held(who) do
        if object.kind == "key" and object.lock == self.lock and object.site == self.site then
            return true
        end
    end
    return false
end

-- Whether a character is up to it: `to` is where they are from its lowest
-- corner.
local function up_to(to, box)
    return to.x > -REACH
        and to.x < box.x + REACH
        and to.z > -REACH
        and to.z < box.z + REACH
        and to.y > -1
        and to.y < box.y
end

return {
    step = function(self, sim)
        local box = self.box
        -- Far enough to see anyone who is up to any side of it.
        for _, other in sim:near(self, vector.magnitude(box) + 1.5) do
            if other.kind == "character" and up_to(sim:toward(self, other), box) and holds_key(self, sim, other) then
                sim:destroy(self)
                return
            end
        end
    end,
}
