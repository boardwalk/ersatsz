-- The rule of each partition of the world. The host may tell it twice of an object that
-- belongs to a dungeon, which is only made if it is not here. The messages are:
-- * make_object: the object's kind, its position `at`, its `orientation` and its values. One
--   of a dungeon has its `index` there, and `making`, a number for the making of the dungeon it is from.
-- * place_made: the current making of a `dungeon`. Its objects from another making go,
--   and the dungeon's own object is told the values that came along. The same making may
--   come again, so what its objects make must have their `making`.
-- * put_object: an `object` that lies in something solid, and a free position `to`.

local types = require("@sim")

-- The parts of a make_object message that are not values.
local NOT_VALUES = { what = true, from = true, kind = true, at = true, orientation = true }

local function is_here(
    self: types.Handle,
    sim: types.Sim,
    dungeon: types.Object?,
    index: number,
    making: types.Value?
): boolean
    for _, object in sim:find_near(self, 0) do
        if object.index == index and object.dungeon == dungeon and object.making == making then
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
        -- message may come twice.
        local made = {}
        local function make(
            kind: string,
            at: types.Position,
            dungeon: types.Object?,
            index: number?,
            values: types.Values,
            orientation: types.Orientation?
        )
            local key = `{dungeon} {index}`
            if index == nil or not made[key] and not is_here(self, sim, dungeon, index, values.making) then
                made[key] = true
                values.dungeon, values.index = dungeon, index
                sim:make(kind, at, values, orientation)
            end
        end
        for _, message in sim:get_messages(self) do
            local dungeon = message.dungeon
            if message.what == "make_object" then
                make(message.kind, message.at, dungeon, message.index, get_values(message), message.orientation)
            elseif message.what == "place_made" then
                for _, object in sim:find_near(self, 0) do
                    if object == dungeon then
                        sim:send(object, "place_made", get_values(message))
                    elseif object.dungeon == dungeon and object.making ~= message.making then
                        sim:destroy(object)
                    end
                end
            elseif message.what == "put_object" then
                local object: types.Object? = message.object
                -- The objects of a dungeon are replaced, not moved.
                if object and object.kind and not object.owner and not object.dungeon then
                    sim:give(object, message.to)
                end
            end
        end
    end,
}

return partition
