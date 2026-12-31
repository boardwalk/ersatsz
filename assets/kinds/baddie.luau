-- A baddie. It walks up to the nearest character in sight, or to whoever hurt it,
-- and strikes about once a second, after a moment in which one can step aside. It
-- goes on for a while after losing sight, but not too far from its home. Once dead,
-- its body lies there for some time, and the first character to use it gets what the
-- baddie carried.

local types = require("@sim")
local animations = require("@game/kinds/shared/animations")
local bodies = require("@game/kinds/shared/bodies")
local coins = require("@game/kinds/shared/coins")
local health = require("@game/kinds/shared/health")
local looks = require("@game/kinds/shared/looks")
local made = require("@game/kinds/shared/made")
local melee_attack = require("@game/kinds/shared/melee_attack")
local movement = require("@game/kinds/shared/movement")

type Baddie = movement.Moving & melee_attack.Attacking & health.Living & made.Made & {
    -- The position that it goes back to.
    home: types.Position?,
    -- The character that it is after, and where that was when last seen.
    chased: types.Object?,
    chased_at: types.Position?,
    -- The world time when it gives up, unless it sees the character again.
    chase_ends: number?,
    -- The world time when its body goes, once it is dead.
    decays_at: number?,
    -- The world time when it was last hurt, for as long as it shows that.
    hurt_at: number?,
    -- True while it carries its loot, and false once that is taken.
    has_loot: boolean?,
    -- The number of the key that it carries, if any, which it shows.
    key_lock: number?,
}
type Self = types.Self<Baddie>

-- It notices characters this near, in metres.
local SIGHT = 12
-- It sees the one that it is after from further away. Walls more than 32 m away may be
-- missing from the ground around it.
local CHASE_SIGHT = 30
local MEMORY = 8 -- seconds
local SPEED = 3 -- metres a second
local CLOSE = 1.2 -- metres
-- It leaves characters alone that are further than this from its home.
local MAX_FROM_HOME = 60 -- metres
local AT_HOME = 1 -- metres
-- It does not walk off an edge with a deeper drop than this, in metres. It looks
-- this far ahead, from the height of a step.
local MAX_DROP = 5
local AHEAD = 0.6
-- A clear way can measure this much too short, in metres.
local ROUNDING = 0.01
local STEP = 0.6
-- It looks from this height, in metres, along a line this thick.
local EYES = 1.2
local SIGHT_RADIUS = 0.1

local MAX_HEALTH = 30 -- three hits
local BODY_STAYS = 180 -- seconds of world time
local COINS = 1
local LOOT_REACH = 1.75 -- metres

local function is_target(other: types.Object): boolean
    return other.kind == "character" and not other.flying and not health.is_dead(other)
end

local STRIKE: melee_attack.Style = {
    lasts = 1,
    hits_from = 0.4,
    hits_until = 0.49,
    side = 0,
    length = 1.3,
    radius = 0.3,
    damage = 5,
    knock = 120,
    is_target = is_target,
}
-- Together with the arm, this reaches about as far as the strike.
local WEAPON = 0.7 -- metres
-- It strikes at characters this near, in metres.
local STRIKE_REACH = 1.6
local STRIKE_HEIGHT = 1.2

local NO_PUSH = vector.create(0, 0, 0)

local function get_ground_distance(to: vector): number
    return math.sqrt(to.x * to.x + to.z * to.z)
end

-- Walls, floors and closed doors are in the way.
local function can_see(self: Self, sim: types.Sim, position: types.Position, to: vector): boolean
    local eyes = sim:add_offset(position, vector.create(0, EYES, 0))
    return sim:measure_clear(self, eyes, to, SIGHT_RADIUS) >= vector.magnitude(to) - SIGHT_RADIUS
end

-- Returns the nearest character that it notices, and the offset to it.
local function find_target(
    self: Self,
    sim: types.Sim,
    position: types.Position,
    from_home: vector
): (types.Object?, vector?)
    local nearest: vector?
    local target: types.Object?
    for _, other in sim:find_near(self, SIGHT) do
        if is_target(other) then
            local to = sim:get_offset(self, other)
            if
                get_ground_distance(from_home + to) <= MAX_FROM_HOME
                and (not nearest or get_ground_distance(to) < get_ground_distance(nearest))
                and can_see(self, sim, position, to)
            then
                nearest, target = to, other
            end
        end
    end
    return target, nearest
end

local function start_chase(self: Self, sim: types.Sim, who: types.Object)
    self.chased = who
    self.chased_at = sim:get_position(who)
    self.chase_ends = sim:get_world_time() + MEMORY
end

local function stop_chase(self: Self)
    if self.chased then
        self.chased = nil
        self.chased_at = nil
        self.chase_ends = nil
    end
end

-- Goes on with a chase, or starts one after a hit. Returns the offset to where it last
-- saw the character, or nil if it is after nobody.
local function find_chased(self: Self, sim: types.Sim, position: types.Position, from_home: vector): vector?
    local attacker = health.find_attacker(self, sim)
    if attacker and attacker.kind ~= nil then
        start_chase(self, sim, attacker)
    end
    local chased = self.chased
    if not chased then
        return nil
    end
    if chased.kind == nil or not is_target(chased) then
        stop_chase(self)
        return nil
    end
    local to = sim:get_offset(self, chased)
    if get_ground_distance(from_home + to) > MAX_FROM_HOME then
        stop_chase(self)
        return nil
    end
    if vector.magnitude(to) <= CHASE_SIGHT and can_see(self, sim, position, to) then
        start_chase(self, sim, chased)
    elseif sim:get_world_time() >= (self.chase_ends or 0) then
        stop_chase(self)
    end
    return if self.chased_at then sim:get_position_offset(position, self.chased_at) else nil
end

-- Returns the push to walk along an offset, until it is within `close` metres.
local function get_push(to: vector, close: number): vector
    local distance = get_ground_distance(to)
    if distance <= close then
        return NO_PUSH
    end
    local pace = SPEED / movement.RUN_SPEED / distance
    return vector.create(to.x * pace, 0, to.z * pace)
end

local function is_edge(self: Self, sim: types.Sim, position: types.Position, push: vector): boolean
    local from = sim:add_offset(position, vector.create(0, STEP, 0))
    local ahead = vector.normalize(push) * AHEAD
    -- A wall is no edge, and the ground cannot be found from inside it.
    if sim:measure_clear(self, from, ahead, SIGHT_RADIUS) < AHEAD - ROUNDING then
        return false
    end
    return sim:find_ground(self, sim:add_offset(from, ahead), STEP + MAX_DROP) == nil
end

-- Returns the push without the part that goes over an edge. Checks each part by itself,
-- because the whole push can meet a wall and slide along it to an edge.
local function keep_off_edges(self: Self, sim: types.Sim, position: types.Position, push: vector): vector
    if not movement.is_on_ground(self) then
        return push
    end
    local x, z = vector.create(push.x, 0, 0), vector.create(0, 0, push.z)
    if x ~= NO_PUSH and is_edge(self, sim, position, x) then
        x = NO_PUSH
    end
    if z ~= NO_PUSH and is_edge(self, sim, position, z) then
        z = NO_PUSH
    end
    -- At an outer corner, only both together go over the edge.
    if x ~= NO_PUSH and z ~= NO_PUSH and is_edge(self, sim, position, push) then
        return if math.abs(push.x) > math.abs(push.z) then x else z
    end
    return x + z
end

-- The body falls to the ground by itself, and others walk over it.
local function step_dead(self: Self, sim: types.Sim)
    movement.put_upright(self, sim)
    if not self.decays_at then
        self.decays_at = sim:get_world_time() + BODY_STAYS
        melee_attack.stop(self)
    end
end

local function can_loot(self: Baddie): boolean
    return self.health == 0 and self.has_loot == true
end

local COLOR = vector.create(0.78, 0.16, 0.14)
-- Its key floats over its head.
local KEY_SIZE = vector.create(0.4, 0.4, 0.4)
local KEY_MIDDLE = vector.create(0, 2.1, 0)
local DEAD_COLOR = vector.create(0.35, 0.35, 0.36)

local baddie: types.Kind<Baddie> = {
    step = function(self, sim)
        local damage = health.take_damage(self, sim, MAX_HEALTH)
        if damage > 0 then
            self.hurt_at = sim:get_world_time()
        elseif self.hurt_at and not animations.is_hurt_shown(self.hurt_at, sim:get_world_time()) then
            self.hurt_at = nil
        end
        if self.health == 0 then
            step_dead(self, sim)
            return
        end
        if made.is_left_over(self, sim) then
            sim:destroy(self)
            return
        end
        local position = sim:get_position(self)
        -- It has no body in its first turn after waking up.
        if not position or not sim:has_body(self) then
            return
        end
        local home: types.Position = self.home or position
        if not self.home then
            self.home = home
        end
        if self.has_loot == nil then
            sim:make("coins", self, { amount = COINS })
            self.has_loot = true
        end
        local from_home = sim:get_position_offset(home, position)
        local who, target = find_target(self, sim, position, from_home)
        local way = target
        if who then
            start_chase(self, sim, who)
        else
            way = find_chased(self, sim, position, from_home)
        end
        local push = NO_PUSH
        -- It stands still and keeps facing the same way until the strike's last test, which
        -- is made up to a turn late.
        local began_at = self.melee_attack_at
        local still_for = STRIKE.hits_until + sim.turn_seconds
        if not began_at or sim:get_seconds_since(began_at) >= still_for then
            push = if way then get_push(way, CLOSE) else get_push(-from_home, AT_HOME)
            push = keep_off_edges(self, sim, position, push)
        end
        local near = target ~= nil
            and get_ground_distance(target) <= STRIKE_REACH
            and math.abs(target.y) <= STRIKE_HEIGHT
        if target and near and not began_at then
            local distance = get_ground_distance(target)
            if distance > 0 then
                sim:set_orientation(self, sim:make_orientation_along(vector.create(target.x, 0, target.z)))
            end
            push = NO_PUSH
        end
        movement.step(self, sim, { push = push, jump = false, jump_pressed = false, down = false })
        melee_attack.step(self, sim, STRIKE, near)
    end,
    get_body = function(self)
        return if self.health == 0 then bodies.LYING else bodies.get_moving(self.in_air_since, self.tucked, self.tilted)
    end,
    get_use_reach = function(self)
        return if can_loot(self) then LOOT_REACH else nil
    end,
    use = function(self, sim, who)
        if not can_loot(self) then
            return
        end
        local amount = 0
        for _, object in sim:get_held(self) do
            if object.kind == "coins" then
                amount += object.amount
                sim:destroy(object)
            else
                sim:give(object, who)
            end
        end
        if amount > 0 then
            coins.add(sim, who, amount)
        end
        self.has_loot = false
        self.key_lock = nil
    end,
    get_look = function(self)
        local look = looks.make_body(if self.health == 0 then DEAD_COLOR else COLOR, WEAPON)
        if self.key_lock then
            looks.add_box(look, KEY_SIZE, KEY_MIDDLE, looks.get_lock_color(self.key_lock))
        end
        return look
    end,
    get_animations = function(self, motion)
        if self.health == 0 then
            return { animations.DEATH }
        end
        local playing: { types.Animation } = { animations.get_moving(motion, self.in_air_since) }
        if self.hurt_at then
            table.insert(playing, animations.get_hurt(motion, self.hurt_at))
        end
        -- Its strike covers that, so that one can always see it coming.
        if self.melee_attack_at then
            table.insert(playing, animations.get_melee_attack(motion, self.melee_attack_at, STRIKE))
        end
        return playing
    end,
}

return baddie
