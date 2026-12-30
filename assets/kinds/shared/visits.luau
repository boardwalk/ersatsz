-- The dungeons that a character has been to. A dungeon tells the character when it goes in.

local id_lists = require("@game/kinds/shared/id_lists")
local types = require("@sim")

-- The value that this script keeps on the character. It lists each dungeon once.
export type Visiting = { dungeons_entered: string? }

local visits = {}

function visits.tell_entered(sim: types.Sim, character: types.Object)
    sim:send(character, "dungeon_entered")
end

-- Reads the messages of dungeons. Call it in every turn of the character.
function visits.step(self: types.Self<Visiting>, sim: types.Sim)
    for _, message in sim:get_messages(self) do
        if message.what == "dungeon_entered" then
            self.dungeons_entered = id_lists.add(self.dungeons_entered, message.from)
        end
    end
end

function visits.has_entered(character: types.Object, dungeon: types.Object): boolean
    return id_lists.has_object(character.dungeons_entered, dungeon)
end

return visits
