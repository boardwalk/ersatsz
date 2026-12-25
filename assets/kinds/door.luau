-- A locked door. A character that holds its key and uses it opens it, which
-- removes both the door and the key.

local types = require("@sim")
local looks = require("./shared/looks")

type Door = {
    -- Its size in metres.
    box: vector,
    -- The number of its lock, within its site.
    lock: number,
    -- The site's number, if it belongs to one.
    site: number?,
}

local function is_matching_key(self: Door, object: types.Object): boolean
    return object.kind == "key" and object.lock == self.lock and object.site == self.site
end

local function find_key(self: Door, sim: types.Sim, who: types.Object): types.Object?
    for _, object in sim:get_held(who) do
        if is_matching_key(self, object) then
            return object
        end
    end
    return nil
end

local door: types.Kind<Door> = {
    use = function(self, sim, who, with)
        local key = with or find_key(self, sim, who)
        if key and is_matching_key(self, key) then
            sim:destroy(key)
            sim:destroy(self)
        end
    end,
    get_look = function(self)
        return looks.make_box(self.box, looks.get_lock_color(self.lock))
    end,
}

return door
