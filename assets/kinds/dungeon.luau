-- A dungeon under the land, with its tower and the way down. Its ground depends only on
-- where the object is, its plan, its seed and the ground that it claims, so every machine
-- makes the same from them. The object lies on the ground, at the corner of its claim. It
-- tells characters when they go in.

local grounds = require("@dungeon")
local kinds = require("@game/dungeon/kinds")
local levels = require("@game/dungeon/level")
local outsides = require("@game/dungeon/outside")
local rooms = require("@game/dungeon/rooms")
local id_lists = require("@game/kinds/shared/id_lists")
local timing = require("@game/kinds/shared/timing")
local visits = require("@game/kinds/shared/visits")
local types = require("@sim")

type Dungeon = {
    -- One of those in assets/dungeon/kinds.luau.
    plan: string,
    seed: number,
    -- The size of the ground that nothing else may use, in metres.
    claim: vector,
    -- From `get_outside`: the lowest corner of its rooms from here, and their size.
    inside_from: vector,
    inside_size: vector,
    -- The characters inside last turn (shared/id_lists.luau).
    characters_inside: string?,
}

-- The way out from a tilted portal is this far above the ground, in cells.
local EXIT_ABOVE = 0.8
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
            size = inside.size,
            entrance = made.entrance_cell,
            make_chance = place.make_chance :: any,
        })
        if level and level.exit then
            local angles = level.exit.angles
            -- One who comes out of a tilted portal needs some space to stand up.
            local above = if angles and (angles.pitch or angles.roll) then EXIT_ABOVE else 0
            level.exit.to = made.exit - inside.low + vector.create(0, above, 0)
            -- South, away from the way in.
            level.exit.to_angles = { yaw = -math.pi / 2 }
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
                self.inside_from, self.inside_size = message.inside_from, message.inside_size
            end
        end
        if not timing.is_time_for(sim, LOOKS_A_SECOND) then
            return
        end
        local from, size = self.inside_from, self.inside_size
        local before = self.characters_inside
        local inside: string? = nil
        -- Far enough to see everyone in the dungeon.
        for _, other in sim:find_near(self, vector.magnitude(from + size)) do
            if other.kind == "character" then
                local offset = sim:get_offset(self, other)
                if is_inside(offset - from, size) then
                    inside = id_lists.add(inside, other)
                    if not id_lists.has_object(before, other) then
                        visits.tell_entered(sim, other)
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
