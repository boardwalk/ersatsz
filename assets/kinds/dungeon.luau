-- A dungeon under the land, with its tower and the way down. The host makes its ground from
-- the object's place, plan, seed and claim, and only for as long as the object exists. The
-- object lies at the corner of the ground that it claims, as low as the lowest room. It
-- tells the host when a character goes in, and when one leaves by the exit.

local types = require("@sim")

type Dungeon = {
    -- One of those in assets/dungeon/kinds.luau.
    plan: string,
    seed: number,
    -- The size of the ground that nothing else may use, in metres.
    claim: vector,
    -- The lowest corner of its rooms and the exit, both from here, and the size of the rooms.
    inside_from: vector,
    inside_size: vector,
    exit: vector,
    -- The ids of the characters inside last turn, separated by commas.
    characters_inside: string?,
}

local EXIT_RADIUS = 3 -- metres, seen from above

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

local dungeon: types.Kind<Dungeon> = {
    step = function(self, sim)
        local from, size, exit = self.inside_from, self.inside_size, self.exit
        local before = self.characters_inside
        local now: string? = nil
        -- Far enough to see everyone in the dungeon and at its exit.
        local reach = math.max(vector.magnitude(from + size), vector.magnitude(exit) + EXIT_RADIUS)
        for _, other in sim:find_near(self, reach) do
            if other.kind == "character" then
                local offset = sim:get_offset(self, other)
                local id = tostring(other)
                if is_inside(offset - from, size) then
                    now = if now then now .. "," .. id else id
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
        if now ~= before then
            self.characters_inside = now
        end
    end,
}

return dungeon
