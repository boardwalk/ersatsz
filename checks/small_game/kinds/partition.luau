-- Makes the objects that the host asks for. An object of a place is not made again while
-- it is there, unless it is from another making of the place. Then it goes.

local types = require("@sim")

local partition: types.Kind = {
    step = function(self, sim)
        -- The objects of each place, by their index.
        local places: { [types.Object]: { [number]: any } } = {}
        for _, object in sim:find_near(self, 0) do
            if object.dungeon then
                places[object.dungeon] = places[object.dungeon] or {}
                places[object.dungeon][object.index] = object
            end
        end
        for _, message in sim:get_messages(self) do
            local place: types.Object? = message.dungeon
            if message.what == "place_made" then
                for _, object in sim:find_near(self, 0) do
                    if object == place then
                        sim:send(object, "place_made", {
                            exit = message.exit,
                            inside_from = message.inside_from,
                            inside_size = message.inside_size,
                        })
                    elseif object.dungeon == place and object.making ~= message.making then
                        sim:destroy(object)
                    end
                end
            elseif message.what == "put_object" then
                sim:give(message.object, message.to)
            elseif message.what == "make_object" then
                local there = if place then places[place] or {} else {}
                local old = if place then there[message.index] else nil
                if old and old.making == message.making then
                    continue
                end
                local values: types.Values = {}
                for name, value in message do
                    values[name] = value
                end
                values.what, values.from, values.kind, values.at, values.orientation = nil, nil, nil, nil, nil
                local made = sim:make(message.kind, message.at, values, message.orientation)
                if place and made then
                    there[message.index] = { making = message.making }
                    places[place] = there
                end
            end
        end
    end,
}

return partition
