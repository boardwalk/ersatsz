-- Harm to whatever can be hurt. It arrives as `hurt` messages with an amount of
-- `damage` and the `attacker`, and each kind decides what happens when its health
-- runs out.

local types = require("@sim")

-- The values that this script keeps on the object.
export type Living = {
    -- Points left.
    health: number?,
    -- The most that it can have.
    max_health: number?,
    -- The capsule that others bump into while it lies there dead.
    body_from: vector?,
    body_to: vector?,
    body_radius: number?,
}

-- After its death animation, the mannequin lies behind its feet. The capsule there is
-- mostly below the ground, so that others walk over the low, round rest. In metres.
local LYING_FROM = 0.1
local LYING_TO = 0.95
local LYING_HEIGHT = 0.25
local LYING_RADIUS = 0.5

local EAST = vector.create(1, 0, 0)

local health = {}

-- Returns true for an object that had health and has none left.
function health.is_dead(object: types.Object): boolean
    return object.health ~= nil and object.health <= 0
end

-- Returns true for whatever the attacks of characters hurt.
function health.is_enemy(object: types.Object): boolean
    return object.kind ~= "character" and not health.is_dead(object)
end

-- Makes others walk over the body from now on.
function health.set_lying_shape(self: types.Self<Living & { facing: vector? }>)
    local facing: vector = self.facing or EAST
    local middle = vector.create(0, LYING_HEIGHT - LYING_RADIUS, 0)
    self.body_from = middle - facing * LYING_FROM
    self.body_to = middle - facing * LYING_TO
    self.body_radius = LYING_RADIUS
end

function health.remove_lying_shape(self: types.Self<Living>)
    self.body_from = nil
    self.body_to = nil
    self.body_radius = nil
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
