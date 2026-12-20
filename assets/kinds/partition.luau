-- Each partition's own rule: what the world speaks to. Told that a key
-- lies somewhere, that a door is shut or that a site stands, it makes the
-- key, the door or the site, unless the one of that id is there already.
--
--   key        id, at (a place)
--   door       id, at (a place), size (metres)
--   site       id, at (a place), size (metres), out (metres)
--   baddie     at (a place): one more baddie, there
--   gone       id: the lock of that id is no more, and its key and its door
--              that lie here go with it
--   site_gone  id: the site of that id is no more, and what lies here for
--              it goes with it

-- Whether the thing of a kind that carries an id under a name is here, and
-- is not one this turn has taken away: one that is no more and one that
-- comes in its place may have the same id, and be told of in the same turn.
local function has(self, sim, kind, name, id, gone)
    if gone and gone[name .. id] then
        return false
    end
    for _, thing in sim:near(self, 0) do
        if thing.kind == kind and thing[name] == id then
            return true
        end
    end
    return false
end

-- Takes away the things here of some kinds that carry an id under a name.
local function take(self, sim, kinds, name, id)
    for _, thing in sim:near(self, 0) do
        if kinds[thing.kind] and thing[name] == id then
            sim:destroy(thing)
        end
    end
end

local LOCKS = { key = true, door = true }
local SITES = { site = true }

return {
    step = function(self, sim)
        -- What this turn has taken away, once it has taken any.
        local gone = nil
        for _, message in sim:messages(self) do
            local id = message.id
            if message.what == "key" and not has(self, sim, "key", "lock", id, gone) then
                sim:make("key", message.at, { lock = id })
            elseif message.what == "door" and not has(self, sim, "door", "lock", id, gone) then
                sim:make("door", message.at, { lock = id, box = message.size })
            elseif message.what == "site" and not has(self, sim, "site", "site", id, gone) then
                sim:make("site", message.at, { site = id, size = message.size, out = message.out })
            elseif message.what == "baddie" then
                sim:make("baddie", message.at, { walks = true })
            elseif message.what == "gone" then
                take(self, sim, LOCKS, "lock", id)
                gone = gone or {}
                gone["lock" .. id] = true
            elseif message.what == "site_gone" then
                take(self, sim, SITES, "site", id)
                gone = gone or {}
                gone["site" .. id] = true
            end
        end
    end,
}
