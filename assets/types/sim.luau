--!strict
-- The types that the scripts of kinds use, from require("@sim").
-- `ersatsz-luaucheck --write` generates this file from src/sim/scripts.cpp, so
-- make changes there. docs/simulation.md explains objects and turns.

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type Position = { read __position: true }

-- How something is turned, in all three directions. Scripts can pass it on but not look
-- inside. `sim:make_orientation` makes one, and `sim:rotate` uses it.
export type Orientation = { read __orientation: true }

-- Any object or character.
export type Handle = {
    read kind: string,
    -- Whoever holds it, or nil if it lies in the world.
    read owner: Object?,
    -- In metres per second.
    read velocity: vector,
    -- Around each direction of the world, in radians per second.
    read angular_velocity: vector,
    -- The way it points, one metre long. `sim:set_orientation` changes it.
    read forward: vector,
}

-- Another object. Its values can be read by name, and are nil if it does not
-- have them. They depend on its kind, so they are not type-checked. Only its
-- own turn can set them.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    read angular_velocity: vector,
    read forward: vector,
    read [string]: any,
}

-- The object whose turn it is, with the values of its kind.
export type Self<Carrying = {}> = Handle & Carrying

-- The values that objects and messages can have.
export type Value = boolean | number | string | vector | Handle | Position | Orientation
export type Values = { [string]: Value? }

-- A position to lie at, or an object or character to hold it.
export type Where = Position | Handle

-- A message, with its values by name. They are not type-checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The values of a request, each with the name of its type.
export type RequestValues = {
    [string]: "boolean" | "number" | "string" | "vector" | "object",
}

-- What to draw for an object, as a list of parts. They are in its own directions: x is
-- forward, y up and z to the right, and its orientation turns them.
export type Look = { Part }
export type Part = Box | Sphere | Model
export type Box = {
    shape: "box",
    -- In metres.
    size: vector,
    -- From the object's position to the middle of the box, or zero.
    middle: vector?,
    -- Red, green and blue, from 0 to 1.
    color: vector,
}

export type Sphere = { shape: "sphere", radius: number, middle: vector?, color: vector }

-- A model with bones, which `get_animations` moves. A look can have one, and only
-- that of an object with a body.
export type Model = {
    shape: "model",
    -- A binary glTF file under assets/.
    file: string,
    -- In metres, from its feet to its top.
    height: number,
    color: vector,
    attached: { Attached }?,
}

-- A box that goes along with a bone of a model, such as something in its hand.
export type Attached = {
    -- The bone's name in the model's file.
    bone: string,
    -- In metres, along the bone's own directions.
    size: vector,
    -- From the start of the bone, or zero.
    middle: vector?,
    color: vector,
}

-- A part of what a model plays. It fades from one to the next.
export type Animation = Clip | Steps
export type Clip = {
    -- Its name in the model's file.
    clip: string,
    -- The second of the clip where it starts, or zero.
    from: number?,
    -- How fast it plays, or 1. Half is 0.5.
    speed: number?,
    -- It stays at its end, instead of starting again. An object that is first seen
    -- with it is at the end already.
    once: boolean?,
    -- The second of the clip where it is now, to keep time with something.
    -- If this goes back, the clip starts again.
    at: number?,
    -- The name of a bone. Only this one and all that hang from it are moved.
    above: string?,
    -- How long it takes to fade in, in seconds, instead of the usual 0.12.
    fade: number?,
}
-- For walking and running. The clips must all start with the same foot.
export type Steps = {
    -- Slowest first. The speed is that of the feet in the clip, in metres a
    -- second at the file's own size. The clips are mixed and played so that the
    -- feet move as fast as the body.
    paces: { { clip: string, speed: number } },
}

-- The body of an object, in metres. Like a look, its shape is in the object's own directions,
-- and the object's orientation turns it. Offsets are from the object's position.
export type Body = {
    -- A sphere needs a `radius`. A box needs a `size`. A capsule needs a `radius`, and goes
    -- around the line between the offsets `from` and `to`.
    shape: "sphere" | "capsule" | "box",
    radius: number?,
    size: vector?,
    from: vector?,
    to: vector?,
    -- The offset to the middle of a sphere or a box, or zero.
    middle: vector?,
    -- "still" is as solid as a wall, and stays where the object is put. "driven" goes at the
    -- velocity that its script sets, whatever is in the way, and carries what stands on it.
    -- "dynamic" is moved by forces and by what it hits. Without one, it is still.
    motion: ("still" | "driven" | "dynamic")?,
    -- In kilograms. A dynamic body needs one.
    mass: number?,
    -- From 0, which slides forever, or 0.5.
    friction: number?,
    -- The share of the speed that is left after hitting something, or 0.
    bounce: number?,
    -- How much gravity pulls a dynamic body: 1 is 9.8 metres a second squared.
    gravity: number?,
    -- Nothing but `sim:set_orientation` turns it.
    locks_rotation: boolean?,
    -- With false, it goes through everything, and attacks miss it.
    solid: boolean?,
}

-- What a body touched on one other object since the last turn.
export type Contact = {
    -- Nil for the ground.
    read object: Object?,
    read position: Position,
    -- How hard the other pushed this body, in kg m/s. It is an estimate.
    read impulse: vector,
    -- How fast the other and this body moved there, just before.
    read velocity: vector,
    read own_velocity: vector,
    -- That of the other, or nil if nothing can push it.
    read mass: number?,
}

-- What `sim:cast` found.
export type Hit = {
    -- How far the ball got, in metres.
    read distance: number,
    -- Points from what was hit to the ball.
    read normal: vector,
    -- Where the ball touches it.
    read position: Position,
    -- How fast that moves there.
    read velocity: vector,
    -- Nil for the ground.
    read object: Object?,
    -- Nil if nothing can push it.
    read mass: number?,
}

-- How the body of an object moves.
export type Motion = {
    -- Along the ground, in metres a second. Against a wall it is zero.
    read speed: number,
    -- Up, in metres a second.
    read rise: number,
    -- The world time of the object's last turn in seconds, to show how far something has gone.
    read world_time: number,
}

-- The simulation. A turn sees its own object's values as they are now, and all else
-- as it was when the tick began. What it changes is applied together when all turns
-- are over, or not at all. Bodies move after that.
export type Sim = {
    -- The time that this turn covers, in seconds: since the object's last one.
    read turn_seconds: number,
    -- Returns the characters, and the objects on the ground, within a distance of
    -- this one, lowest id first. A partition gets everything in it.
    read find_near: (self: Sim, me: Handle, metres: number) -> { Object },
    -- Returns the offset in metres from this object to the other.
    read get_offset: (self: Sim, me: Handle, other: Handle) -> vector,
    -- Returns what an object or character holds, lowest id first.
    read get_held: (self: Sim, by: Handle) -> { Object },
    -- Returns the messages sent to this object since its last turn.
    read get_messages: (self: Sim, me: Handle) -> { Message },
    -- Returns what the character's player asked for since its last turn. Each has
    -- exactly the values that the kind's `requests` declares.
    read get_requests: (self: Sim, me: Handle) -> { Message },
    -- Returns the value of one of the controls of a character's player, each part
    -- from -1 to 1. A held button is (1, 0, 0), and a control at rest is zero.
    read get_control: (self: Sim, me: Handle, name: string) -> vector,
    -- Returns true while a control of a character's player is not at rest.
    read is_held: (self: Sim, me: Handle, name: string) -> boolean,
    -- Returns true in the first tick that a control is not at rest.
    read is_pressed: (self: Sim, me: Handle, name: string) -> boolean,
    -- Returns true if this object has a body that can move by now. The functions
    -- below that take `me` need one, except `has_ground`, `find_path_hit` and
    -- `set_orientation`.
    read has_body: (self: Sim, me: Handle) -> boolean,
    -- Sets how fast the body goes, in metres a second. Forces and what it hits can
    -- still change that, unless its motion is "driven".
    read set_velocity: (self: Sim, me: Handle, velocity: vector) -> (),
    -- Sets how fast the body turns around each direction of the world, in radians a
    -- second.
    read set_angular_velocity: (self: Sim, me: Handle, velocity: vector) -> (),
    -- Pushes the body of this object or of another one near it, once. The impulse is
    -- in kg m/s: a force in newtons times `sim.turn_seconds`. With a position, the
    -- push can turn the body. It does nothing to one that is not dynamic.
    read push: (self: Sim, object: Handle, impulse: vector, at: Position?) -> (),
    -- Returns what the body touched since the last turn: the ground first, and then
    -- objects by id.
    read get_contacts: (self: Sim, me: Handle) -> { Contact },
    -- Finds the first solid thing that a ball hits along an offset, or a ray without a
    -- radius. It passes through this object, and through dynamic bodies lighter than
    -- `lightest` kilograms. Everything is where it was when the tick began.
    read cast: (self: Sim, me: Handle, from: Position, offset: vector, radius: number?, lightest: number?) -> Hit?,
    -- Returns true once the body is below all the ground there is.
    read has_fallen: (self: Sim, me: Handle) -> boolean,
    -- Puts the object with its body at a position, through anything in the way. Use `travel` for
    -- a position that is not close by.
    read set_position: (self: Sim, me: Handle, position: Position) -> (),
    -- Sends the body to a position anywhere in the world, at rest, when the tick ends.
    -- Adds 1 to `me.travels`, as going through a portal does.
    read travel: (self: Sim, me: Handle, position: Position) -> (),
    -- Finds the ground straight below a position, within `reach` metres.
    read find_ground: (self: Sim, me: Handle, from: Position, reach: number) -> Position?,
    -- Returns how many metres a ball can move along an offset before it hits the
    -- ground or a wall.
    read measure_clear: (self: Sim, me: Handle, from: Position, offset: vector, radius: number) -> number,
    -- Returns true if `find_path_hit` works now. An object without a body gets the
    -- ground around it while `me.needs_ground` is true, from the tick after it is
    -- set or the object wakes up.
    read has_ground: (self: Sim, me: Handle) -> boolean,
    -- Finds the first thing that a ball hits along an offset: ground, a wall, a portal or
    -- a body. Returns the distance to it, or nil if nothing is in the way, and the object
    -- if it is a body. For those that can move, the ball has the size `body_radius`. All are
    -- where they were when the tick began. The way must stay within 16 m of this object.
    read find_path_hit: (self: Sim, me: Handle, from: Position, offset: vector, radius: number, body_radius: number, ignored: Handle?) -> (number?, Object?),
    -- Returns the objects whose bodies a hit shape touches, lowest id first. The shape is
    -- a capsule around the line between two offsets from the feet, in the world's
    -- directions. The others are where they were when the tick began, and this body is
    -- where it is now.
    read find_hits: (self: Sim, me: Handle, from: vector, to: vector, radius: number) -> { Object },
    -- Returns the position of an object. It is at the feet of whatever stands.
    read get_position: (self: Sim, object: Handle) -> Position?,
    -- Returns how an object is turned. `object.forward` is the way it points.
    read get_orientation: (self: Sim, object: Handle) -> Orientation,
    -- Turns this object, with its body and its look. It needs no body. Others see it
    -- from the next tick, and the body turns when this one ends.
    read set_orientation: (self: Sim, me: Handle, orientation: Orientation) -> (),
    -- Returns an orientation from angles in radians. Without any, forward is east.
    -- Yaw turns to the left, then pitch raises the front, and roll lowers the right
    -- side.
    read make_orientation: (self: Sim, yaw: number?, pitch: number?, roll: number?) -> Orientation,
    -- Returns the orientation that points forward along a direction, without a roll.
    read make_orientation_along: (self: Sim, way: vector) -> Orientation,
    -- Returns an orientation turned further by another, along the world's directions.
    read rotate_orientation: (self: Sim, orientation: Orientation, by: Orientation) -> Orientation,
    -- Converts a vector from the directions of an object with this orientation
    -- (forward, up and right) to the world's (east, up and south).
    read rotate: (self: Sim, orientation: Orientation, vector: vector) -> vector,
    -- Converts a vector from the world's directions to those of an object with this
    -- orientation.
    read rotate_back: (self: Sim, orientation: Orientation, vector: vector) -> vector,
    -- Returns the position at an offset in metres from another.
    read add_offset: (self: Sim, position: Position, offset: vector) -> Position,
    -- Returns the world's time in seconds, which goes on while this object sleeps and
    -- while the world is closed.
    read get_world_time: (self: Sim) -> number,
    -- Returns the seconds since a world time, or less than zero if it is still to come.
    -- Use this to measure short times, because 0.3 seconds are exactly 0.3 here, and
    -- subtracting world times leaves an error that can cost a turn.
    read get_seconds_since: (self: Sim, moment: number) -> number,
    -- Returns the offset in metres from one position to another.
    read get_position_offset: (self: Sim, from: Position, to: Position) -> vector,
    -- Returns how far away the object can be used from, in metres, or nil if it cannot
    -- be used now. Its kind says so (`get_use_reach`).
    read get_use_reach: (self: Sim, object: Handle) -> number?,
    -- Runs the object's `use` function as a turn of its own, with the object whose
    -- turn it is as the user.
    read use: (self: Sim, object: Handle, with: Handle?) -> (),
    -- Sends a message to another object, for its next turn. It may never be read.
    -- This is how to change something about another object.
    read send: (self: Sim, to: Handle, what: string, with: Values?) -> (),
    -- Creates an object, which exists from the next tick. Returns nil if the kind
    -- does not exist.
    read make: (self: Sim, kind: string, where: Where, carrying: Values?, orientation: Orientation?, velocity: vector?) -> Object?,
    -- Gives an object to another holder, or puts it down at a position.
    read give: (self: Sim, object: Handle, where: Where) -> (),
    -- Destroys an object and everything it holds.
    read destroy: (self: Sim, object: Handle) -> (),
}

-- A script returns one of these, with any of the functions. `Carrying` is the
-- type of the object's values. Nothing checks that an object is made with all
-- of them.
export type Kind<Carrying = {}> = {
    -- Runs every tick for each object of the kind that lies in the world.
    step: ((self: Self<Carrying>, sim: Sim) -> ())?,
    -- Runs when another object uses this one (`sim:use`). `with` is another
    -- object that the user chose to use it with. It may do nothing.
    use: ((self: Self<Carrying>, sim: Sim, who: Object, with: Object?) -> ())?,

    -- The `get_` functions return something about an object from its values,
    -- which they cannot change. They are only called again when a value that
    -- they read has changed.

    -- Returns how far away the object can be used from, in metres, or nil if it
    -- is no use now. Without this function, it is 1.75 for a kind with `use`.
    -- Characters prefer objects with a longer reach.
    get_use_reach: ((self: Carrying) -> number?)?,
    -- Returns how long the object lies there after someone puts it down, in
    -- seconds of world time. With `math.huge` it stays. Without this function,
    -- it is 10 minutes. An object can also set `self.decays_at` itself.
    get_decay_time: ((self: Carrying) -> number)?,
    -- Returns the object's body, or nil for none. Others bump into it, and attacks can hit
    -- it. When the answer changes, the body is the new one from the next tick.
    get_body: ((self: Carrying) -> Body?)?,
    -- Returns what the object looks like. Only the program that draws calls it.
    -- Without this function, only a marker shows the object.
    get_look: ((self: Carrying) -> Look)?,
    -- Returns what the model of the object's look plays. Each covers the ones before
    -- it. This depends on the motion too, so reading less of `motion` means fewer
    -- calls.
    get_animations: ((self: Carrying, motion: Motion) -> { Animation })?,

    -- What a character's player can ask of it, by name (`sim:get_requests`).
    -- They come from other machines, so anything not declared is ignored.
    requests: { [string]: RequestValues }?,
}

return nil
