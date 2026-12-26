-- One kind of dungeon, with one room. A ball lies in front of a gate across the
-- room, and the way out is behind it.

local types = require("@dungeon")

local WIDTH, HEIGHT = 16, 10 -- cells
local PASSAGE = 8
local GATE = 24 -- from the entrance

local function make_level(request: types.Request, attempt: number): types.Level?
    local chance = request:make_chance(attempt)
    -- The engine must try again after a failure, and remember which attempt worked.
    if chance:choose_below(4) == 0 then
        return nil
    end
    local length = 40 + 2 * chance:choose_below(12)
    local entrance = request.entrance
    local function get_cell(east: number, up: number, south: number): vector
        return entrance + vector.create(east, up, south)
    end
    local exit = PASSAGE + length - 6
    return {
        attempt = attempt,
        spaces = {
            {
                {
                    low = get_cell(PASSAGE, 0, -WIDTH / 2),
                    size = vector.create(length, HEIGHT, WIDTH),
                },
            },
            { { low = get_cell(0, 0, -3), size = vector.create(PASSAGE, 6, 6) } },
        },
        parts = {
            {
                shape = "ramp",
                low = get_cell(GATE + 6, 0, -WIDTH / 2),
                size = vector.create(4, 2, 4),
                high_side = "east",
            },
        },
        objects = {
            { kind = "ball", at = get_cell(PASSAGE + 6, 0, 0), values = {} },
            {
                kind = "gate",
                at = get_cell(GATE, 0, -WIDTH / 2),
                values = { box = vector.create(1, HEIGHT, WIDTH) / 2 },
            },
        },
        exit = { at = get_cell(exit, 0, 0), side = "east" },
        circuit = {
            get_cell(PASSAGE + 2, 0, 0),
            get_cell(PASSAGE + 6, 0, 0),
            get_cell(GATE - 3, 0, 0),
            get_cell(exit, 0, 0),
            get_cell(exit + 2, 0, 0),
        },
        room_names = { "hall" },
        drops = {},
        doors = { { from = get_cell(GATE - 3, 0, 0), to = get_cell(GATE + 4, 0, 0) } },
    }
end

local generator: types.Generator = {
    kinds = { { name = "hall", shape = vector.create(4, 8, 4) } },
    generate = function(request)
        for attempt = request.first_attempt, request.first_attempt + 100 do
            local level = make_level(request, attempt)
            if level then
                return level
            end
        end
        return nil
    end,
    make_samples = function()
        return {}
    end,
}

return generator
