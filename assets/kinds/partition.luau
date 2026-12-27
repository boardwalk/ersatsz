-- The rule of each partition of the world. The host tells it which objects there are,
-- and may tell it again. So an object that belongs to a dungeon is not made again while
-- it is here. The messages are:
-- * make_object: the object's kind, its place `at`, and its values.
-- * site_entrance_placed: a free place `at` beside a dungeon's entrance, on the ground.

local types = require("@sim")

-- The parts of a make_object message that are not values.
local NOT_VALUES = { what = true, from = true, kind = true, at = true }

-- The other objects of a dungeon are counted from zero.
local BIND_POINT_INDEX = -1

-- In metres. Part of a bind point is below the ground, which may slope.
local BIND_POINT_SIZE = vector.create(0.5, 1.75, 0.5)
local BIND_POINT_DEPTH = 0.5
-- Only dungeons with this plan have one outside, because one at each would be too many.
local PLAN_WITH_BIND_POINT = "crypt"

local function is_here(self: types.Handle, sim: types.Sim, dungeon: types.Object?, index: number): boolean
    for _, object in sim:find_near(self, 0) do
        if object.index == index and object.dungeon == dungeon then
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
            at: types.Place,
            dungeon: types.Object?,
            index: number?,
            values: types.Values
        )
            local key = `{dungeon} {index}`
            if index == nil or not made[key] and not is_here(self, sim, dungeon, index) then
                made[key] = true
                values.dungeon, values.index = dungeon, index
                sim:make(kind, at, values)
            end
        end
        for _, message in sim:get_messages(self) do
            local dungeon = message.dungeon
            if message.what == "make_object" then
                make(message.kind, message.at, dungeon, message.index, get_values(message))
            elseif message.what == "site_entrance_placed" and message.plan == PLAN_WITH_BIND_POINT then
                local at = sim:add_offset(message.at, vector.create(0, -BIND_POINT_DEPTH, 0))
                make("bind_point", at, dungeon, BIND_POINT_INDEX, { box = BIND_POINT_SIZE })
            end
        end
    end,
}

return partition
