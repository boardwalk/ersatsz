-- Harm to whatever can be hurt. It arrives as `hurt` messages with an amount of
-- `damage`, and each kind decides what happens when its health runs out. With
-- `leaves_no_body`, as from a pit, whatever would leave a body is gone at once.

local types = require("@sim")

-- The values that this script keeps on the object.
export type Living = {
    -- Points left.
    health: number?,
    -- The most that it can have.
    max_health: number?,
}

local health = {}

-- Returns true for an object that had health and has none left.
function health.is_dead(object: types.Object): boolean
    return object.health ~= nil and object.health <= 0
end

-- Returns true for whatever the attacks of characters hurt.
function health.is_enemy(object: types.Object): boolean
    return object.kind ~= "character" and not health.is_dead(object)
end

-- Takes the damage of this tick from the health, which starts at `max`. Returns
-- the damage.
function health.take_damage(self: types.Self<Living>, sim: types.Sim, max: number): number
    if self.max_health ~= max then
        self.max_health = max
        self.health = max
    end
    local damage = 0
    for _, message in sim:get_messages(self) do
        if message.what == "hurt" then
            damage += message.damage
        end
    end
    if damage > 0 then
        self.health = math.max((self.health or max) - damage, 0)
    end
    return damage
end

-- Returns true if what hurt it in this tick leaves no body behind.
function health.should_vanish(self: types.Self<Living>, sim: types.Sim): boolean
    for _, message in sim:get_messages(self) do
        if message.what == "hurt" and message.leaves_no_body then
            return true
        end
    end
    return false
end

return health
