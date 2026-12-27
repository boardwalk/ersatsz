-- Makes the objects that the host asks for. An object of a site is not made again while
-- it is there.

local types = require("@sim")

local partition: types.Kind = {
    step = function(self, sim)
        -- The objects of each site, by their index.
        local sites: { [types.Object]: { [number]: types.Handle } } = {}
        for _, object in sim:find_near(self, 0) do
            if object.dungeon then
                sites[object.dungeon] = sites[object.dungeon] or {}
                sites[object.dungeon][object.index] = object
            end
        end
        for _, message in sim:get_messages(self) do
            local site: types.Object? = message.dungeon
            if message.what == "make_object" then
                local there = if site then sites[site] or {} else {}
                if site and there[message.index] then
                    continue
                end
                local values: types.Values = {}
                for name, value in message do
                    values[name] = value
                end
                values.what, values.from, values.kind, values.at = nil, nil, nil, nil
                local made = sim:make(message.kind, message.at, values)
                if site and made then
                    there[message.index] = made
                    sites[site] = there
                end
            end
        end
    end,
}

return partition
