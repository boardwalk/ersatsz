-- A key: it lies where it was put until a character comes to it, and is
-- that character's from then on.
--
--   lock   which lock it is the key of, of those of its site
--   site   the site's number, if it is of one

local REACH = 0.8 -- metres, along the floor each way

return {
    step = function(self, sim)
        for _, other in sim:near(self, 2) do
            if other.kind == "character" then
                local to = sim:toward(self, other)
                if math.abs(to.x) < REACH and math.abs(to.z) < REACH and to.y > -1 and to.y < 1.5 then
                    sim:give(self, other)
                    return
                end
            end
        end
    end,
}
