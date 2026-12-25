-- The plan of a crypt, which is the same for every seed. Only its layout differs.
-- docs/dungeon-reasons.md tells what happened to it. The dead are deepest, and
-- the great tomb is last.

local plans = require("./plan")

type Room = {
    name: string,
    -- The names of the room designs that suit it.
    designs: { string },
    has_chest: boolean?,
    has_bind_point: boolean?,
}

type Way = {
    from: string,
    to: string,
    lock: number?,
    is_barred: boolean?,
}

-- The first is the start, and the second is the goal.
local ROOMS: { Room } = {
    { name = "entrance", designs = { "plain" } },
    { name = "great tomb", designs = { "dais", "pillars" }, has_chest = true },

    { name = "lookout", designs = { "closet" } },
    { name = "chapel", designs = { "hall" } },
    { name = "caretaker's room", designs = { "plain" } },
    { name = "vestry", designs = { "closet" } },

    { name = "first gallery", designs = { "gallery" } },
    { name = "small tomb 1", designs = { "closet" } },
    { name = "small tomb 2", designs = { "closet" } },
    { name = "fallen floor", designs = { "pit" } },
    { name = "second gallery", designs = { "gallery" } },
    { name = "small tomb 3", designs = { "closet" } },
    { name = "small tomb 4", designs = { "closet" } },
    { name = "third gallery", designs = { "gallery" } },
    { name = "small tomb 5", designs = { "closet" } },

    { name = "behind the sealed door", designs = { "plain" }, has_bind_point = true },
    { name = "first lower gallery", designs = { "gallery" } },
    { name = "large tomb 1", designs = { "plain" }, has_chest = true },
    { name = "large tomb 2", designs = { "plain" }, has_chest = true },
    { name = "broken stairs", designs = { "steps" } },
    { name = "second lower gallery", designs = { "gallery" } },
    { name = "large tomb 3", designs = { "plain" }, has_chest = true },
    { name = "large tomb 4", designs = { "plain" } },

    { name = "long hall", designs = { "gallery" } },
    { name = "last room", designs = { "plain" } },
}

local WAYS: { Way } = {
    { from = "entrance", to = "lookout" },
    { from = "entrance", to = "chapel" },
    { from = "chapel", to = "caretaker's room" },
    { from = "caretaker's room", to = "vestry" },
    { from = "chapel", to = "first gallery" },

    { from = "first gallery", to = "small tomb 1" },
    { from = "first gallery", to = "small tomb 2" },
    { from = "first gallery", to = "fallen floor" },
    { from = "fallen floor", to = "second gallery" },
    { from = "second gallery", to = "small tomb 3" },
    { from = "second gallery", to = "small tomb 4" },
    { from = "second gallery", to = "third gallery" },
    { from = "third gallery", to = "small tomb 5" },
    -- The tunnel that the robbers dug.
    { from = "third gallery", to = "lookout", is_barred = true },
    { from = "third gallery", to = "behind the sealed door", lock = 1 },

    { from = "behind the sealed door", to = "first lower gallery" },
    { from = "first lower gallery", to = "large tomb 1" },
    { from = "first lower gallery", to = "large tomb 2" },
    { from = "first lower gallery", to = "broken stairs" },
    { from = "broken stairs", to = "second lower gallery" },
    { from = "second lower gallery", to = "large tomb 3" },
    { from = "second lower gallery", to = "large tomb 4" },

    { from = "second lower gallery", to = "long hall" },
    { from = "long hall", to = "last room", lock = 2 },
    { from = "last room", to = "great tomb" },
}

-- The room of each key.
local KEYS = { "caretaker's room", "large tomb 4" }

local crypt = {}

function crypt.make_plan(): plans.Plan
    local numbers: { [string]: number } = {}
    local plan: plans.Plan = {
        room_count = #ROOMS,
        passages = {},
        keys = {},
        designs = {},
        chests = {},
        bind_points = {},
        is_goal_lowest = true,
    }
    for number, room in ROOMS do
        numbers[room.name] = number
        plan.designs[number] = room.designs
        if room.has_chest then
            table.insert(plan.chests, number)
        end
        if room.has_bind_point then
            table.insert(plan.bind_points, number)
        end
    end
    for _, way in WAYS do
        table.insert(plan.passages, {
            from = numbers[way.from],
            to = numbers[way.to],
            is_drop = false,
            lock = way.lock,
            is_barred = way.is_barred,
        })
    end
    for key, name in KEYS do
        plan.keys[key] = numbers[name]
    end
    return plan
end

return crypt
