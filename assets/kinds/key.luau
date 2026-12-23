-- A key: it lies where it was put until a character uses it, and is that
-- character's from then on, until it is used up on its door.
--
--   lock   which lock it is the key of, of those of its site
--   site   the site's number, if it is of one

return {
    used = function(self, sim, who)
        if self.owner == nil then
            sim:give(self, who)
        end
    end,
}
