-- Each partition's own rule: what the world speaks to. It has objects lie
-- where the world says they do, and takes them away again, and knows
-- nothing of what any of them is.
--
--   lay    kind, at (a place): an object of that kind is to lie there,
--          carrying whatever else is said. One that says which it is of
--          the objects of a site, or of the level (nth, and for a site's,
--          site), is not made if that one lies here already.
--   gone   site: the site of that number is no more, and what lies here
--          of it goes with it

local types = require("@sim")

-- What of being told to lay an object is not for the object to carry.
local TELLING = { what = true, from = true, kind = true, at = true }

-- Whether the object that is the nth of a site, or of the level, lies here.
local function lies(self: types.Handle, sim: types.Sim, site: number?, nth: number): boolean
    for _, object in sim:near(self, 0) do
        if object.nth == nth and object.site == site then
            return true
        end
    end
    return false
end

local partition: types.Kind = {
    step = function(self, sim)
        -- What a turn sees is how the tick began, so what this one has done
        -- is kept: the sites whose objects it has taken away, since one that
        -- is made again is told of in the same turn; and which objects it has
        -- laid, since one may be told of twice.
        local gone, laid = {}, {}
        for _, message in sim:messages(self) do
            local site, nth = message.site, message.nth
            if message.what == "gone" then
                for _, object in sim:near(self, 0) do
                    if object.site == site then
                        sim:destroy(object)
                    end
                end
                gone[site] = true
            elseif message.what == "lay" then
                local which = `{site} {nth}`
                local over = site ~= nil and gone[site]
                if nth == nil or not laid[which] and (over or not lies(self, sim, site, nth)) then
                    laid[which] = true
                    local carrying: types.Values = {}
                    for name, value in message do
                        if not TELLING[name] then
                            carrying[name] = value
                        end
                    end
                    sim:make(message.kind, message.at, carrying)
                end
            end
        end
    end,
}

return partition
