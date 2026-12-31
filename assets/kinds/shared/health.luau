-- Harm to whatever can be hurt. It arrives as `hurt` messages with an amount of
-- `damage` and the `attacker`, if any, and each kind decides what happens when its
-- health runs out. A message can also have a `knock`, in kg m/s, which `movement`
-- turns into a push.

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
    local left: number? = object.health
    return object.kind ~= "character" and left ~= nil and left > 0
end

-- Takes the damage of this turn from the health, which starts at `max`. Returns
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

-- Returns whoever hurt the object in this turn, or one of them.
function health.find_attacker(self: types.Handle, sim: types.Sim): types.Object?
    for _, message in sim:get_messages(self) do
        local attacker: types.Object? = message.attacker
        if message.what == "hurt" and attacker then
            return attacker
        end
    end
    return nil
end

return health
