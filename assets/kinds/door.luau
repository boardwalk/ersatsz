-- A door, shut and solid: it is gone when one who holds its key asks it to
-- open.

local function holds_key(self, sim, who)
    for _, thing in sim:held(who) do
        if thing.kind == "key" and thing.lock == self.lock then
            return true
        end
    end
    return false
end

return {
    step = function(self, sim)
        for _, message in sim:messages(self) do
            if message.what == "open" and holds_key(self, sim, message.from) then
                sim:destroy(self)
                return
            end
        end
    end,
}
