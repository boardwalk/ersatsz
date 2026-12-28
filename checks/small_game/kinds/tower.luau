-- Brings a place: a room under the ground, a ramp down to it in a trench, and a tower.
-- Tells the host when a character enters the room, and when one leaves by its exit.

local grounds = require("@dungeon")
local hall = require("@game/dungeon/hall")
local types = require("@sim")

type Tower = {
    -- From get_outside: the lowest corner of the room's box and the exit, both from
    -- here, and the size of the box.
    inside_from: vector,
    inside_size: vector,
    exit: vector,
}

local EXIT_RADIUS = 3 -- metres

-- In cells.
local ROOMS = vector.create(160, 64, 160)
local ENTRANCE = vector.create(0, 40, 100)
local MAX_LENGTH = 128
local HALF_WIDTH = 4
local COVER = 6
local TOWER_WIDTH, TOWER_HEIGHT = 12, 84

local function make_point(east: number, south: number): vector
    return vector.create(east, 0, south)
end

local function make_outside(place: grounds.Place, land: grounds.Land): grounds.Outside?
    if place.size.x < ROOMS.x + MAX_LENGTH or place.size.z < ROOMS.z then
        return nil
    end
    local east = place.size.x - ROOMS.x
    local lowest = land:measure(make_point(east, 0), make_point(east + ROOMS.x, ROOMS.z))
    local inside = { low = vector.create(east, math.floor(lowest) - COVER - ROOMS.y, 0), size = ROOMS }
    local entrance = inside.low + ENTRANCE
    local north, south = entrance.z - HALF_WIDTH, entrance.z + HALF_WIDTH
    -- Long enough for a ramp that can be walked, from the ground at its west end.
    local length = 2 * math.ceil(-entrance.y / 8) * 8
    local west = entrance.x - length
    if length > MAX_LENGTH or land:has_wall(make_point(west, north), make_point(entrance.x, south)) then
        return nil
    end
    local _, top = land:measure(make_point(west, north), make_point(west + land.block, south))
    local _, highest = land:measure(make_point(west, north), make_point(entrance.x, south))
    if math.ceil(top) <= entrance.y or 2 * (math.ceil(top) - entrance.y) > length then
        return nil
    end
    local hole = {
        low = vector.create(west, entrance.y, north),
        size = vector.create(length, math.ceil(highest) + 1 - entrance.y, 2 * HALF_WIDTH),
    }
    local tower_west, tower_north = west + 16, north - 24
    local tower_ground = land:measure(
        make_point(tower_west, tower_north),
        make_point(tower_west + TOWER_WIDTH, tower_north + TOWER_WIDTH)
    )
    local exit = vector.create(west + 8, math.ceil(land:get_height(west + 8, south + 12)), south + 12)
    return {
        inside = inside,
        parts = {
            {
                shape = "ramp",
                low = hole.low,
                size = vector.create(length, math.ceil(top) - entrance.y, 2 * HALF_WIDTH),
                high_side = "west",
            },
            {
                shape = "box",
                low = vector.create(tower_west, math.floor(tower_ground) - 4, tower_north),
                size = vector.create(TOWER_WIDTH, TOWER_HEIGHT + 4, TOWER_WIDTH),
            },
        },
        holes = { hole },
        blocked = {
            { low = make_point(west, north), size = make_point(length, 2 * HALF_WIDTH) },
            { low = make_point(tower_west, tower_north), size = make_point(TOWER_WIDTH, TOWER_WIDTH) },
        },
        entrance = vector.create(west - 6, land:get_height(west - 6, entrance.z), entrance.z),
        objects = {},
        values = { exit = exit / 2, inside_from = inside.low / 2, inside_size = ROOMS / 2 },
    }
end

local tower: types.Kind<Tower> & grounds.Ground = {
    plans = { "hall" },

    get_claim = function(_plan)
        return { size = make_point(ROOMS.x + MAX_LENGTH, ROOMS.z), uneven = 80, height = TOWER_HEIGHT }
    end,

    get_outside = make_outside,

    get_inside = function(place, outside)
        local level = hall.generate({ entrance = ENTRANCE, make_chance = place.make_chance :: any })
        if level and level.exit then
            level.exit.to = outside.values.exit :: vector * 2 - (outside.inside :: grounds.Box).low
        end
        return level
    end,

    step = function(self, sim)
        for _, message in sim:get_messages(self) do
            if message.what == "place_made" then
                self.inside_from, self.inside_size, self.exit =
                    message.inside_from, message.inside_size, message.exit
            end
        end
        -- Holds a value for each character that is inside.
        local values: any = self
        local reach = math.max(vector.magnitude(self.inside_from + self.inside_size), vector.magnitude(self.exit) + EXIT_RADIUS)
        for _, other in sim:find_near(self, reach) do
            if other.kind ~= "character" then
                continue
            end
            local name = `inside {other}`
            local offset = sim:get_offset(self, other)
            local from_corner = offset - self.inside_from
            local is_inside = vector.clamp(from_corner, vector.zero, self.inside_size) == from_corner
            if is_inside and not values[name] then
                values[name] = true
                sim:send_to_world("place_entered", { character = other })
            elseif not is_inside and values[name] then
                values[name] = nil
                if vector.magnitude(offset - self.exit) <= EXIT_RADIUS then
                    sim:send_to_world("place_finished", { character = other })
                end
            end
        end
    end,
}

return tower
