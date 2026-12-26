-- The rule of each partition of the world. The host tells it which objects there are,
-- and may tell it again. So an object that belongs to a site is not made again while
-- it is here. The messages are:
-- * make_object: the object's kind, its place `at`, and its values.
-- * site_placed: the lowest corner `at` of a dungeon, its size, and the way to its exit.
-- * site_entrance_placed: a free place `at` beside the entrance, on the ground.
-- * remove_site_objects: the objects of a site are to go.

local types = require("@sim")

-- The parts of a make_object message that are not values.
local NOT_VALUES = { what = true, from = true, kind = true, at = true }

-- The objects of a dungeon are counted from zero.
local SITE_INDEX = -1
local BIND_POINT_INDEX = -2

-- In metres. Part of a bind point is below the ground, which may slope.
local BIND_POINT_SIZE = vector.create(0.5, 1.75, 0.5)
local BIND_POINT_DEPTH = 0.5
-- Only the first site has one outside, because one at every site would be too many.
local SITE_WITH_BIND_POINT = 1

local function is_here(self: types.Handle, sim: types.Sim, site: number?, index: number): boolean
    for _, object in sim:find_near(self, 0) do
        if object.index == index and object.site == site then
            return true
        end
    end
    return false
end

local function get_values(message: types.Message): types.Values
    local values: types.Values = {}
    for name, value in message :: any do
        if not NOT_VALUES[name] then
            values[name] = value
        end
    end
    return values
end

local partition: types.Kind = {
    step = function(self, sim)
        -- Changes take effect after the turn, so this turn's are remembered: a
        -- message may come twice, or a site be removed and made again.
        local removed, made = {}, {}
        local function make(kind: string, at: types.Place, site: number?, index: number?, values: types.Values)
            local key = `{site} {index}`
            local was_removed = site ~= nil and removed[site]
            if index == nil or not made[key] and (was_removed or not is_here(self, sim, site, index)) then
                made[key] = true
                values.site, values.index = site, index
                sim:make(kind, at, values)
            end
        end
        for _, message in sim:get_messages(self) do
            local site = message.site
            if message.what == "remove_site_objects" then
                for _, object in sim:find_near(self, 0) do
                    if object.site == site then
                        sim:destroy(object)
                    end
                end
                removed[site] = true
            elseif message.what == "make_object" then
                make(message.kind, message.at, site, message.index, get_values(message))
            elseif message.what == "site_placed" then
                make("site", message.at, site, SITE_INDEX, { size = message.size, exit = message.exit })
            elseif message.what == "site_entrance_placed" and site == SITE_WITH_BIND_POINT then
                local at = sim:add_offset(message.at, vector.create(0, -BIND_POINT_DEPTH, 0))
                make("bind_point", at, site, BIND_POINT_INDEX, { box = BIND_POINT_SIZE })
            end
        end
    end,
}

return partition
