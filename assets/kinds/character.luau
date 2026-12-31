-- A player's character. It reads its player's controls, moves, uses and drops
-- objects, and attacks. The skill in slot 1 is a melee attack, which sweeps
-- across the front and hurts what it touches. The one in slot 2 is a ranged
-- attack, which goes where the camera looks. When its health runs out, it lies
-- there for a moment, and then goes back to its bind position with full health.

local types = require("@sim")
local animations = require("@game/kinds/shared/animations")
local bodies = require("@game/kinds/shared/bodies")
local health = require("@game/kinds/shared/health")
local looks = require("@game/kinds/shared/looks")
local melee_attack = require("@game/kinds/shared/melee_attack")
local movement = require("@game/kinds/shared/movement")
local ranged_attack = require("@game/kinds/shared/ranged_attack")
local visits = require("@game/kinds/shared/visits")

type Character = movement.Moving & melee_attack.Attacking & ranged_attack.Attacking & health.Living & visits.Visiting & {
    -- The name that its player gave it. The host sets it. Without accounts, there is none.
    name: string?,
    -- The flags of that player's account, separated by commas. The host sets these too.
    account_flags: string?,
    -- The object that `use` would use now, for the client to show.
    usable: types.Object?,
    -- The world time when health comes back, while some is missing.
    heals_at: number?,
    -- The position it goes back to when its health runs out: where it started, or
    -- where it last used a bind point.
    bind_position: types.Position?,
    -- True if a melee attack started during the ranged attack that still goes on. Its
    -- animation is over then.
    ranged_attack_covered: boolean?,
    -- The button of an attack that was pressed before the last attack ended, and the world
    -- time of that.
    early_attack: string?,
    early_attack_at: number?,
    -- The world time when it goes back there, while it is dead.
    returns_at: number?,
    -- The direction on the ground, the player's own turning of the camera and
    -- the angle of the stick when the push began, in radians.
    steer_way: number?,
    steer_turned: number?,
    steer_angle: number?,
    -- A sprint goes on by itself, until the player takes the stick again.
    sprinting: boolean?,
    -- The world time when the stick came to rest, while it still sprints.
    sprint_rests_at: number?,
}
type Self = types.Self<Character>

local NO_PUSH = vector.create(0, 0, 0)

-- The stick keeps its direction on the ground while the camera turns by
-- itself, until the stick changes direction by more than this.
local STEER_AGAIN = math.rad(25)

-- A stick that is flicked round is at rest for a moment, which does not end a
-- sprint.
local SPRINT_REST = 0.13 -- seconds
-- In a sprint that goes on by itself, a stick pushed less than this counts as at rest. A
-- released one can swing past its middle.
local STICK_TAKEN = 0.5

-- An attack still starts if its button was pressed this long before the last one ended.
local EARLY_ATTACK = 0.15 -- seconds
-- If both are pressed in one turn, the last one counts.
local ATTACK_BUTTONS = { "slot_2", "slot_1" }

-- Distances to objects are from this far above the feet, in metres.
local USE_FROM = 0.8
-- Facing does not matter for objects this near.
local AT_FEET = 0.5
-- Objects further away than this are not looked at. It has to cover the longest reach and
-- the size of the largest door, because a door's position is one of its corners.
local USE_SEARCH = 8

-- Dropped objects land in front of the character, or under its feet if there
-- is no room or the ground differs too much. In metres.
local DROP_REACH = 64
local DROP_FROM = 0.5
local DROP_BEFORE = 0.8
local DROP_ROUND = 0.2
local DROP_OVER = 0.8
local DROP_STEP = 1.0

local MAX_HEALTH = 50
-- Health comes back a point at a time, once this long has passed without harm.
local HEAL_AFTER = 5 -- seconds
local HEAL_EACH = 0.2 -- seconds
-- The death animation takes 3.4 of these.
local DEAD_FOR = 4 -- seconds

local MELEE: melee_attack.Style = {
    lasts = 0.3,
    hits_from = 0.03,
    hits_until = 0.15,
    side = math.rad(60),
    length = 1.8,
    radius = 0.35,
    damage = 10,
    knock = 200,
    is_target = health.is_enemy,
}

-- Together with the arm, this reaches about as far as the melee attack.
local WEAPON = 1.1 -- metres

local RANGED: ranged_attack.Style = {
    lasts = 0.8,
    leaves_after = 0.13,
    lift = math.rad(14),
    speed = 35,
    gravity = 10,
    range = 50,
    -- The same as the melee attack's.
    radius = 0.35,
    damage = 10,
    knock = 160,
}

-- Returns an angle between -pi and pi.
local function wrap_angle(angle: number): number
    return (angle + math.pi) % (2 * math.pi) - math.pi
end

-- Returns the camera's yaw and pitch, and the turning that was the player's own, in
-- radians. A yaw of 0 is north, and it grows to the left. The pitch is positive looking down.
local function get_camera_angles(self: Self, sim: types.Sim): (number, number, number)
    -- A control goes from -1 to 1, so angles are sent in half turns.
    local sent = sim:get_control(self, "camera")
    return sent.x * math.pi, sent.y * math.pi, sent.z * math.pi
end

local function forget_steering(self: Self)
    if self.steer_way ~= nil then
        self.steer_way = nil
        self.steer_turned = nil
        self.steer_angle = nil
    end
end

local function make_push(heading: number): vector
    return vector.create(-math.sin(heading), 0, -math.cos(heading))
end

-- Returns the push of a sprint that goes on by itself: the way the character went when the
-- stick was released, turned by the player's own turning of the camera since then.
local function get_push_onward(self: Self, sim: types.Sim): vector
    local yaw, _, turned = get_camera_angles(self, sim)
    local way = self.steer_way or 0
    if self.steer_angle then
        way = math.atan2(-self.forward.x, -self.forward.z)
        self.steer_angle = nil
    elseif yaw ~= 0 or turned ~= 0 then
        way = wrap_angle(way + turned - (self.steer_turned or 0))
    else
        -- With the map open, no camera is sent.
        turned = self.steer_turned or 0
    end
    if self.steer_way ~= way or self.steer_turned ~= turned then
        self.steer_way = way
        self.steer_turned = turned
    end
    return make_push(way)
end

-- Turns the stick into a push along the ground: east and south. The camera's
-- yaw says which way is forward. Without a camera, it is north.
local function get_push(self: Self, sim: types.Sim, stick: vector): vector
    local length = vector.magnitude(stick)
    if length == 0 then
        forget_steering(self)
        return NO_PUSH
    end
    local yaw, _, turned = get_camera_angles(self, sim)
    -- 0 is straight ahead and a right turn is negative.
    local angle = math.atan2(-stick.x, stick.y)
    local way: number = self.steer_way or 0
    local start_turned = self.steer_turned or 0
    local start_angle = self.steer_angle or 0
    if self.steer_way == nil or self.steer_angle == nil or math.abs(wrap_angle(angle - start_angle)) > STEER_AGAIN then
        way = yaw + angle
        start_turned = turned
        start_angle = angle
        self.steer_way = way
        self.steer_turned = turned
        self.steer_angle = angle
    end
    local heading = way + (turned - start_turned) + wrap_angle(angle - start_angle)
    return make_push(heading) * math.min(length, 1)
end

local function set_sprint(self: Self, sprinting: boolean, rests_at: number?)
    local value = if sprinting then true else nil
    if self.sprinting ~= value then
        self.sprinting = value
    end
    local rests = if sprinting then rests_at else nil
    if self.sprint_rests_at ~= rests then
        self.sprint_rests_at = rests
    end
end

-- The button starts a sprint during a push, or if it is held when one begins. The sprint
-- goes on without the stick, and ends when that is pushed again.
local function update_sprint(self: Self, sim: types.Sim, pushing: boolean, was_resting: boolean)
    local sprinting = self.sprinting == true
    local rests_at = self.sprint_rests_at
    if not sprinting then
        sprinting = pushing and (sim:is_pressed(self, "sprint") or was_resting and sim:is_held(self, "sprint"))
    elseif pushing and rests_at then
        sprinting = sim:get_seconds_since(rests_at) < SPRINT_REST
    end
    set_sprint(self, sprinting, if pushing then nil else rests_at or sim:get_world_time())
end

-- Returns the push along the ground, and updates the sprint.
local function steer(self: Self, sim: types.Sim): vector
    local stick = sim:get_control(self, "move") * vector.create(1, 1, 0)
    if self.sprinting and vector.magnitude(stick) < STICK_TAKEN then
        stick = NO_PUSH
    end
    local pushing = stick ~= NO_PUSH
    update_sprint(self, sim, pushing, self.steer_way == nil)
    if self.sprinting and not pushing then
        return get_push_onward(self, sim)
    end
    return get_push(self, sim, stick)
end

-- Returns the offset from the point that the character reaches from to the
-- nearest point of an object.
local function get_reach_offset(self: Self, sim: types.Sim, other: types.Object): vector
    local to = sim:get_offset(self, other) - vector.create(0, USE_FROM, 0)
    -- Whatever has a size is a box, with its lowest corner at its position.
    local size = other.size
    if size then
        local orientation = sim:get_orientation(other)
        local nearest = vector.clamp(sim:rotate_back(orientation, -to), vector.zero, size)
        to += sim:rotate(orientation, nearest)
    end
    return to
end

-- Returns the distance to a usable object as a share of its reach, and up to
-- double that for one to the side. The lowest is the best to use.
local function get_use_score(self: Self, sim: types.Sim, other: types.Object): number?
    local reach = sim:get_use_reach(other)
    if not reach then
        return nil
    end
    local offset = get_reach_offset(self, sim, other)
    local distance = vector.magnitude(offset)
    if distance >= reach then
        return nil
    end
    local score = distance / reach
    local along = math.sqrt(offset.x * offset.x + offset.z * offset.z)
    if along <= AT_FEET then
        return score
    end
    local facing = self.forward
    local ahead = (offset.x * facing.x + offset.z * facing.z) / along
    return if ahead >= 0 then score * (2 - ahead) else nil
end

-- Finds the object that `use` would use.
local function find_usable(self: Self, sim: types.Sim): types.Object?
    local found: types.Object? = nil
    local best = math.huge
    for _, other in sim:find_near(self, USE_SEARCH) do
        local score = get_use_score(self, sim, other)
        if score and score < best then
            found = other
            best = score
        end
    end
    return found
end

-- Uses an object that the character holds: with the object in front if there
-- is one, and by itself if not.
local function use_held(self: Self, sim: types.Sim, held: types.Object?, faced: types.Object?)
    if held and held.owner == self then
        if faced then
            sim:use(faced, held)
        else
            sim:use(held)
        end
    end
end

local function find_ground_below(self: Self, sim: types.Sim, position: types.Position): types.Position?
    local from = sim:add_offset(position, vector.create(0, DROP_FROM, 0))
    return sim:find_ground(self, from, DROP_FROM + DROP_REACH)
end

-- Puts down an object that the character holds. It keeps it if there is no
-- ground.
local function drop(self: Self, sim: types.Sim, held: types.Object?)
    local feet = sim:get_position(self)
    if not held or held.owner ~= self or not feet then
        return
    end
    local below = find_ground_below(self, sim, feet)
    local offset = self.forward * DROP_BEFORE
    local over = sim:add_offset(feet, vector.create(0, DROP_OVER, 0))
    local clear = sim:measure_clear(self, over, offset, DROP_ROUND)
    local ahead = find_ground_below(self, sim, sim:add_offset(feet, offset * (clear / DROP_BEFORE)))
    local at = below
    if below and ahead and math.abs(sim:get_position_offset(below, ahead).y) <= DROP_STEP then
        at = ahead
    end
    if at then
        sim:give(held, at)
    end
end

local function set_early_attack(self: Self, button: string?, pressed_at: number?)
    if self.early_attack ~= button or self.early_attack_at ~= pressed_at then
        self.early_attack = button
        self.early_attack_at = pressed_at
    end
end

-- Returns the button of the attack that starts now, if any. There is one attack at a time,
-- but a melee attack can start once the projectile has left.
local function get_attack(self: Self, sim: types.Sim): string?
    local button, pressed_at = self.early_attack, self.early_attack_at
    for _, each in ATTACK_BUTTONS do
        if sim:is_pressed(self, each) then
            button, pressed_at = each, sim:get_world_time()
        end
    end
    if button and pressed_at and sim:get_seconds_since(pressed_at) <= EARLY_ATTACK then
        local is_ready = not self.melee_attack_at
        if button == "slot_1" then
            is_ready = is_ready and not ranged_attack.is_preparing(self)
        else
            is_ready = is_ready and not self.ranged_attack_at
        end
        if not is_ready then
            set_early_attack(self, button, pressed_at)
            return nil
        end
    else
        button = nil
    end
    set_early_attack(self, nil, nil)
    return button
end

-- Remembers where it stands now if it has no bind position, or if a bind point says
-- so.
local function update_bind_position(self: Self, sim: types.Sim)
    local wanted = self.bind_position == nil
    for _, message in sim:get_messages(self) do
        wanted = wanted or message.what == "bind"
    end
    if wanted then
        self.bind_position = sim:get_position(self)
    end
end

-- Lies there, and then goes to the bind position. The body falls to the ground by itself.
local function step_dead(self: Self, sim: types.Sim)
    movement.put_upright(self, sim)
    local now = sim:get_world_time()
    local returns_at = self.returns_at
    if not returns_at then
        self.returns_at = now + DEAD_FOR
        self.heals_at = nil
        self.usable = nil
        set_sprint(self, false)
        set_early_attack(self, nil, nil)
        forget_steering(self)
        melee_attack.stop(self)
        ranged_attack.stop(self)
    elseif now >= returns_at then
        self.returns_at = nil
        self.health = MAX_HEALTH
        if self.bind_position then
            sim:travel(self, self.bind_position)
        end
    end
end

-- Takes the harm of this turn, or heals.
local function step_health(self: Self, sim: types.Sim)
    local damage = health.take_damage(self, sim, MAX_HEALTH)
    local left = self.health or MAX_HEALTH
    if left == 0 then
        return
    end
    if damage > 0 then
        self.heals_at = sim:get_world_time() + HEAL_AFTER
    elseif self.heals_at and sim:get_seconds_since(self.heals_at) >= 0 then
        self.health = math.min(left + 1, MAX_HEALTH)
        self.heals_at = if left + 1 < MAX_HEALTH then sim:get_world_time() + HEAL_EACH else nil
    end
end

local COLOR = vector.create(0.22, 0.72, 0.30)

local function is_admin(self: Self): boolean
    local flags = self.account_flags
    return flags ~= nil and table.find(string.split(flags, ","), "admin") ~= nil
end

-- Only admins can fly. Nothing bumps into them or hits them meanwhile.
local function update_flying(self: Self, sim: types.Sim)
    local wants = self.flying == true
    if sim:is_pressed(self, "toggle_flying") then
        wants = not wants
    end
    local flies = if wants and is_admin(self) then true else nil
    if self.flying ~= flies then
        self.flying = flies
    end
end

local character: types.Kind<Character> = {
    -- Choices that the player makes in a panel.
    requests = {
        use = { object = "object" },
        drop = { object = "object" },
    },
    step = function(self, sim)
        if not sim:has_body(self) then
            return
        end
        update_bind_position(self, sim)
        visits.step(self, sim)
        step_health(self, sim)
        if self.health == 0 then
            step_dead(self, sim)
            return
        end
        local faced = find_usable(self, sim)
        if self.usable ~= faced then
            self.usable = faced
        end
        for _, request in sim:get_requests(self) do
            if request.what == "use" then
                use_held(self, sim, request.object, faced)
            elseif request.what == "drop" then
                drop(self, sim, request.object)
            end
        end
        if faced and sim:is_pressed(self, "use") then
            sim:use(faced)
        end
        update_flying(self, sim)
        local push = steer(self, sim)
        movement.step(self, sim, {
            push = push,
            sprint = self.sprinting,
            jump = sim:is_held(self, "jump"),
            jump_pressed = sim:is_pressed(self, "jump"),
            down = sim:is_held(self, "fly_down"),
        })
        local attack = get_attack(self, sim)
        melee_attack.step(self, sim, MELEE, attack == "slot_1")
        local yaw, pitch = get_camera_angles(self, sim)
        ranged_attack.step(self, sim, RANGED, attack == "slot_2", yaw, pitch)
        if self.melee_attack_at and self.ranged_attack_at then
            self.ranged_attack_covered = true
        elseif self.ranged_attack_covered and not self.ranged_attack_at then
            self.ranged_attack_covered = nil
        end
    end,
    get_body = function(self)
        if self.flying then
            return bodies.UNTOUCHABLE
        end
        return if self.health == 0 then bodies.LYING else bodies.get_moving(self.in_air_since, self.tucked, self.tilted)
    end,
    get_look = function()
        return looks.make_body(COLOR, WEAPON)
    end,
    get_animations = function(self, motion)
        if self.health == 0 then
            return { animations.DEATH }
        end
        local playing: { types.Animation } = { animations.get_moving(motion, self.in_air_since) }
        if self.melee_attack_at then
            table.insert(playing, animations.get_melee_attack(motion, self.melee_attack_at, MELEE))
        elseif self.ranged_attack_at and not self.ranged_attack_covered then
            table.insert(playing, animations.get_ranged_attack(motion, self.ranged_attack_at, RANGED))
        end
        return playing
    end,
}

return character
