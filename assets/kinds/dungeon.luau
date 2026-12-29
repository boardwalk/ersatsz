-- A dungeon under the land, with its tower and the way down. Its ground depends only on
-- where the object is, its plan, its seed and the ground that it claims, so every machine
-- makes the same from them. The object lies on the ground, at the corner of its claim. It
-- tells the host when a character goes in, and when one leaves by the exit.

local grounds = require("@dungeon")
local kinds = require("@game/dungeon/kinds")
local levels = require("@game/dungeon/level")
local outsides = require("@game/dungeon/outside")
local rooms = require("@game/dungeon/rooms")
local types = require("@sim")

type Dungeon = {
    -- One of those in assets/dungeon/kinds.luau.
    plan: string,
    seed: number,
    -- The size of the ground that nothing else may use, in metres.
    claim: vector,
    -- From `get_outside`: the lowest corner of its rooms and the exit, both from here,
    -- and the size of the rooms.
    inside_from: vector,
    inside_size: vector,
    exit: vector,
    -- The ids of the characters inside last turn, separated by commas.
    characters_inside: string?,
}

local EXIT_RADIUS = 3 -- metres, seen from above
-- It looks for characters this often. One that runs gets 2 m further in between.
local LOOKS_A_SECOND = 5

local function is_inside(offset: vector, size: vector): boolean
    return offset.x >= 0
        and offset.x < size.x
        and offset.y >= 0
        and offset.y < size.y
        and offset.z >= 0
        and offset.z < size.z
end

local function is_listed(list: string?, id: string): boolean
    return list ~= nil and string.find("," .. list .. ",", "," .. id .. ",", 1, true) ~= nil
end

local function find_plan(name: string): kinds.Kind
    for _, kind in kinds do
        if kind.name == name then
            return kind
        end
    end
    error(`a dungeon has no plan named {name}`)
end

local plans = {}
for index, kind in kinds do
    plans[index] = kind.name
end

local dungeon: types.Kind<Dungeon> & grounds.Ground = {
    plans = plans,

    get_claim = function(plan)
        return outsides.get_claim(find_plan(plan).shape)
    end,

    get_outside = function(place, land)
        local plan = find_plan(place.plan)
        return outsides.make(place, land, plan.shape, plan.has_bind_point == true)
    end,

    get_inside = function(place, outside)
        local made = (outside :: any) :: outsides.Outside
        local inside = made.inside :: grounds.Box
        local level = find_plan(place.plan).generate({
            kind = place.plan,
            size = inside.size,
            entrance = made.entrance_cell,
            make_chance = place.make_chance :: any,
        })
        if level and level.exit then
            level.exit.to = made.exit - inside.low
        end
        return level
    end,

    make_samples = function()
        local samples = {}
        for index, rotations in rooms.DESIGNS do
            samples[index] = levels.make_sample(rotations[1])
        end
        return samples
    end,

    step = function(self, sim)
        -- The host says so when the ground was made again, in case it is not as it was.
        for _, message in sim:get_messages(self) do
            if message.what == "place_made" then
                self.inside_from, self.inside_size, self.exit =
                    message.inside_from, message.inside_size, message.exit
            end
        end
        local now = sim:get_world_time()
        if math.floor(now * LOOKS_A_SECOND) == math.floor((now - sim.turn_seconds) * LOOKS_A_SECOND) then
            return
        end
        local from, size, exit = self.inside_from, self.inside_size, self.exit
        local before = self.characters_inside
        local inside: string? = nil
        -- Far enough to see everyone in the dungeon and at its exit.
        local reach = math.max(vector.magnitude(from + size), vector.magnitude(exit) + EXIT_RADIUS)
        for _, other in sim:find_near(self, reach) do
            if other.kind == "character" then
                local offset = sim:get_offset(self, other)
                local id = tostring(other)
                if is_inside(offset - from, size) then
                    inside = if inside then inside .. "," .. id else id
                    if not is_listed(before, id) then
                        sim:send_to_world("place_entered", { character = other })
                    end
                elseif is_listed(before, id) then
                    local from_exit = offset - exit
                    if math.sqrt(from_exit.x * from_exit.x + from_exit.z * from_exit.z) <= EXIT_RADIUS then
                        sim:send_to_world("place_finished", { character = other })
                    end
                end
            end
        end
        if inside ~= before then
            self.characters_inside = inside
        end
    end,
}

return dungeon
