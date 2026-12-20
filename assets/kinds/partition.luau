-- Each partition's own rule: what the world speaks to. Told that a key
-- lies somewhere or that a door is shut, it makes the key or the door,
-- unless the one of that lock is there already.
--
--   key      id, at (a place)
--   door     id, at (a place), size (metres)
--   baddie   at (a place): one more baddie, there

local function has(self, sim, kind, lock)
    for _, thing in sim:near(self, 0) do
        if thing.kind == kind and thing.lock == lock then
            return true
        end
    end
    return false
end

return {
    step = function(self, sim)
        for _, message in sim:messages(self) do
            if message.what == "key" and not has(self, sim, "key", message.id) then
                sim:make("key", message.at, { lock = message.id })
            elseif message.what == "door" and not has(self, sim, "door", message.id) then
                sim:make("door", message.at, { lock = message.id, box = message.size })
            elseif message.what == "baddie" then
                sim:make("baddie", message.at, { walks = true })
            end
        end
    end,
}
