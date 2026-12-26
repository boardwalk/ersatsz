-- The locks of a door. One can have several, each with its own key, and they can be
-- opened in any order.

local types = require("@sim")

-- The values that this script reads and keeps on the door.
export type Locked = {
    -- The number of its first lock, and how many it has: 1 if that is missing. Barred
    -- doors have none.
    lock: number?,
    lock_count: number?,
    -- The locks that are open, as a bit for each. The first one is bit 0.
    open_locks: number?,
}

local door_locks = {}

local function get_bit(first: number, number: number): number
    return bit32.lshift(1, number - first)
end

-- Returns true if the door needs the key with this number.
function door_locks.is_locked(door: Locked, number: number): boolean
    local first = door.lock
    if first == nil or number < first or number >= first + (door.lock_count or 1) then
        return false
    end
    return not bit32.btest(door.open_locks or 0, get_bit(first, number))
end

function door_locks.open(self: types.Self<Locked>, number: number)
    if self.lock then
        self.open_locks = bit32.bor(self.open_locks or 0, get_bit(self.lock, number))
    end
end

function door_locks.has_locks_left(self: Locked): boolean
    return (self.open_locks or 0) + 1 < bit32.lshift(1, self.lock_count or 1)
end

return door_locks
