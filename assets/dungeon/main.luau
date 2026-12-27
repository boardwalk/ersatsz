-- Makes a dungeon inside a box of the world, its envelope. The same request
-- must always give the same dungeon, because only the request is saved and sent.
-- docs/dungeons.md explains how it works.

local kinds = require("@game/dungeon/kinds")
local levels = require("@game/dungeon/level")
local rooms = require("@game/dungeon/rooms")
local types = require("@dungeon")

local function find_kind(name: string): kinds.Kind
    for _, kind in kinds do
        if kind.name == name then
            return kind
        end
    end
    error(`there is no kind of dungeon named {name}`)
end

local generator: types.Generator = {
    kinds = kinds,

    generate = function(request)
        return find_kind(request.kind).generate(request)
    end,

    make_samples = function()
        local samples = {}
        for index, rotations in rooms.DESIGNS do
            samples[index] = levels.make_sample(rotations[1])
        end
        return samples
    end,
}

return generator
