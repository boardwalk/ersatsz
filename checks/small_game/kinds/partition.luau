-- Makes the objects that the host asks for and one for each site, and removes those of a
-- site. An object of
-- a site is not made again while it is there.

local types = require("@sim")

local partition: types.Kind = {
    step = function(self, sim)
        -- The objects of each site, by their index.
        local sites: { [number]: { [number]: types.Handle } } = {}
        for _, object in sim:find_near(self, 0) do
            if object.site then
                sites[object.site] = sites[object.site] or {}
                sites[object.site][object.index] = object
            end
        end
        for _, message in sim:get_messages(self) do
            local site: number? = message.site
            if message.what == "remove_site_objects" and site then
                for _, object in sites[site] or {} do
                    sim:destroy(object)
                end
                sites[site] = nil
            elseif message.what == "site_placed" and site then
                if not (sites[site] and sites[site][-1]) then
                    local values = { site = site, index = -1, size = message.size, exit = message.exit }
                    sim:make("site", message.at, values)
                end
            elseif message.what == "make_object" then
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
