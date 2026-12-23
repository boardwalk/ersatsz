-- The rule of each partition of the world. It handles two messages from the
-- host. make_object has the object's kind, its place `at`, and its values, and
-- is ignored if its site already has an object with the same index here.
-- remove_site_objects removes the objects of a site.

local types = require("@sim")

-- The parts of a make_object message that are not values.
local NOT_VALUES = { what = true, from = true, kind = true, at = true }

local function is_here(self: types.Handle, sim: types.Sim, site: number?, index: number): boolean
    for _, object in sim:find_near(self, 0) do
        if object.index == index and object.site == site then
            return true
        end
    end
    return false
end

local partition: types.Kind = {
    step = function(self, sim)
        -- Changes take effect after the turn, so this turn's are remembered: a
        -- message may come twice, or a site be removed and made again.
        local removed, made = {}, {}
        for _, message in sim:get_messages(self) do
            local site, index = message.site, message.index
            if message.what == "remove_site_objects" then
                for _, object in sim:find_near(self, 0) do
                    if object.site == site then
                        sim:destroy(object)
                    end
                end
                removed[site] = true
            elseif message.what == "make_object" then
                local key = `{site} {index}`
                local was_removed = site ~= nil and removed[site]
                if index == nil or not made[key] and (was_removed or not is_here(self, sim, site, index)) then
                    made[key] = true
                    local values: types.Values = {}
                    for name, value in message do
                        if not NOT_VALUES[name] then
                            values[name] = value
                        end
                    end
                    sim:make(message.kind, message.at, values)
                end
            end
        end
    end,
}

return partition
