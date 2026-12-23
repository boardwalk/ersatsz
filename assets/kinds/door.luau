-- A door, shut and solid. Used by one who holds its key, or with its key, it
-- is gone, and the key with it.

local types = require("@sim")

type Door = {
    -- How big it is, in metres, from where this lies.
    box: vector,
    -- Which lock it has, of those of its site.
    lock: number,
    -- The site's number, if it is of one.
    site: number?,
}

local function fits(self: Door, object: types.Object): boolean
    return object.kind == "key" and object.lock == self.lock and object.site == self.site
end

-- Its key, if a character holds it.
local function key_of(self: Door, sim: types.Sim, who: types.Object): types.Object?
    for _, object in sim:held(who) do
        if fits(self, object) then
            return object
        end
    end
    return nil
end

local door: types.Kind<Door> = {
    used = function(self, sim, who, with)
        local key = with or key_of(self, sim, who)
        if key and fits(self, key) then
            sim:destroy(key)
            sim:destroy(self)
        end
    end,
}

return door
