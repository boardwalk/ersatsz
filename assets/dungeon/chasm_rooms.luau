-- The rooms around a chasm: their air with doorways and windows, and what stands in
-- them. A room keeps clear lanes from the middle of each of its places to the next,
-- and to its doors. All else happens in the corners between the lanes.

local grid = require("./chasm_grid")
local lattice = require("./lattice")
local plans = require("./chasm_plan")
local rects = require("./rects")
local types = require("@dungeon")
local walkways = require("./chasm_walkways")

type Side = types.Side
type Chance = types.Chance
type Rect = rects.Rect
type Plan = plans.Plan
type Room = plans.Room

local rooms = {}

local DOORWAY_HEIGHT = 9
local WINDOW_SILL = 2
-- The height of the floor between two storeys, where a room is as high as it can be.
local FLOOR_THICKNESS = 1
local MEZZANINE_THICKNESS = 2

local CORNERS = {
    vector.create(-1, 0, -1),
    vector.create(1, 0, -1),
    vector.create(-1, 0, 1),
    vector.create(1, 0, 1),
}

-- The things that stand in a room.
type Style = "plain" | "pillars" | "thick corners" | "crates" | "low walls" | "divided"
local STYLES: { Style } = { "plain", "pillars", "thick corners", "crates", "low walls", "divided" }

export type Built = {
    -- The air of each room, in their order.
    air: { { types.Box } },
    parts: { types.Part },
    -- A free corner of each room, for something that stands on the floor.
    corners: { vector },
    -- The height of each room's air.
    heights: { number },
}

local function add_boxes(boxes: { types.Box }, list: { Rect }, low: number, high: number)
    for _, rect in rects.split(list) do
        table.insert(boxes, {
            low = vector.create(rect.west, low, rect.north),
            size = vector.create(rect.east - rect.west, high - low, rect.south - rect.north),
        })
    end
end

-- Returns the ground of rectangles of places, inside the walls.
function rooms.get_ground(list: { Rect }): { Rect }
    local ground = {}
    local corner = vector.create(grid.HALF, 0, grid.HALF)
    local wall = vector.create(1, 0, 1)
    for index, rect in list do
        local first = grid.get_middle(vector.create(rect.west, 0, rect.north)) - corner
        local last = grid.get_middle(vector.create(rect.east, 0, rect.south)) - corner
        ground[index] = rects.make_between(first + wall, last - wall)
    end
    return ground
end

-- Makes a box in the wall on one side of a place. `from` and `to` are along the wall.
local function make_opening(place: vector, side: Side, from: number, to: number, low: number, high: number): types.Box
    local direction = lattice.DIRECTIONS[side]
    local across = vector.create(math.abs(direction.z), 0, math.abs(direction.x))
    local edge = grid.get_middle(place) + direction * grid.HALF
    return walkways.make_box(
        edge - direction + across * from + vector.create(0, low, 0),
        edge + direction + across * to + vector.create(0, high, 0)
    )
end

function rooms.make_doorway(door: plans.Door): types.Box
    return make_opening(door.place, door.side, -3, 3, 0, DOORWAY_HEIGHT)
end

-- Adds openings from a room to the chasm that nobody can walk through.
local function add_windows(plan: Plan, chance: Chance, number: number, air: { types.Box })
    local room = plan.rooms[number]
    for _, column in room.floors do
        for _, side in lattice.SIDES do
            local index = grid.get_side_index(column, side)
            if not plans.is_chasm(plan, grid.get_neighbor(column, side)) or plan.used_sides[index] then
                continue
            end
            local roll = chance:choose_below(100)
            if number == plans.START then
                table.insert(air, make_opening(column, side, -7, 7, 0, DOORWAY_HEIGHT))
            elseif number == plans.GOAL or roll < 15 then
                for slit = -1, 1 do
                    table.insert(air, make_opening(column, side, 3 * slit, 3 * slit + 1, WINDOW_SILL, 8))
                end
            elseif roll < 70 then
                table.insert(air, make_opening(column, side, -5, 5, WINDOW_SILL, DOORWAY_HEIGHT))
            end
        end
    end
end

local function is_beside_ramp(room: Room, place: vector): boolean
    local stairs = room.stairs
    if stairs == nil then
        return false
    end
    local across = lattice.DIRECTIONS[stairs.ramp_side]
    return vector.dot(place - stairs.foot, across) == 0
end

-- Adds the upper floor of a room with stairs, and the ramp to it.
local function add_stairs(room: Room, stairs: plans.Stairs, parts: { types.Part })
    local up, across = lattice.DIRECTIONS[stairs.up_side], lattice.DIRECTIONS[stairs.ramp_side]
    local foot = grid.get_middle(stairs.foot)
    local height = vector.create(0, grid.STOREY_CELLS, 0)
    local ramp = walkways.make_box(foot + across * 2, foot + across * 6 + up * 24 + height)
    table.insert(parts, {
        shape = "ramp" :: "ramp",
        low = ramp.low,
        size = ramp.size,
        high_side = stairs.up_side,
    })
    -- The upper floor covers the last places of the room.
    local last = stairs.foot + up * 2
    local ground = rooms.get_ground(room.rects)[1]
    local near = grid.get_middle(last) - up * grid.HALF
    local list = { ground }
    -- Leaves out all that is before its edge.
    local far = near - up * 100
    local side = vector.create(math.abs(up.z), 0, math.abs(up.x)) * 100
    list = rects.remove(list, rects.make_between(near - side, far + side))
    for _, rect in list do
        local top = near.y + grid.STOREY_CELLS
        table.insert(parts, {
            shape = "box" :: "box",
            low = vector.create(rect.west, top - MEZZANINE_THICKNESS, rect.north),
            size = vector.create(rect.east - rect.west, MEZZANINE_THICKNESS, rect.south - rect.north),
        })
    end
end

-- Returns the ground of a square in one corner of a place, `near` to `far` from the
-- middle.
local function get_corner(place: vector, corner: vector, near: number, far: number): Rect
    local middle = grid.get_middle(place)
    return rects.make_between(middle + corner * near, middle + corner * far)
end

type Furnishing = { ground: { Rect }, parts: { types.Part } }

local function fill_corner(
    furnishing: Furnishing,
    chance: Chance,
    style: Style,
    place: vector,
    corner: vector,
    is_inner: boolean
)
    if style == "pillars" and is_inner then
        furnishing.ground = rects.remove(furnishing.ground, get_corner(place, corner, 4, 6))
    elseif style == "thick corners" and not is_inner then
        furnishing.ground = rects.remove(furnishing.ground, get_corner(place, corner, 4, grid.HALF))
    elseif (style == "crates" or style == "low walls") and chance:choose_below(100) < 45 then
        local rect = get_corner(place, corner, 4, 7)
        local middle = grid.get_middle(place)
        local height = if style == "crates" then 2 + chance:choose_below(3) else 2
        if style == "low walls" then
            rect = rects.make_between(
                middle + corner * vector.create(3, 0, 5),
                middle + corner * vector.create(7, 0, 6)
            )
        end
        table.insert(furnishing.parts, {
            shape = "box" :: "box",
            low = vector.create(rect.west, middle.y, rect.north),
            size = vector.create(rect.east - rect.west, height, rect.south - rect.north),
        })
    end
end

-- Leaves only a doorway between two places of the same room.
local function add_divider(furnishing: Furnishing, place: vector, side: Side)
    local direction = lattice.DIRECTIONS[side]
    local across = vector.create(math.abs(direction.z), 0, math.abs(direction.x))
    local edge = grid.get_middle(place) + direction * grid.HALF
    for _, way in { -1, 1 } do
        furnishing.ground = rects.remove(
            furnishing.ground,
            rects.make_between(edge - direction + across * way * 3, edge + direction + across * way * grid.HALF)
        )
    end
end

local function fill_room(
    plan: Plan,
    chance: Chance,
    room: Room,
    furnishing: Furnishing,
    kept: { [number]: boolean }
)
    local style = STYLES[1 + chance:choose_below(#STYLES)]
    for _, place in room.floors do
        -- Neither beside the ramp, nor on or under the upper floor.
        local is_under = table.find(room.floors, place + vector.create(0, 1, 0)) ~= nil
        if is_beside_ramp(room, place) or is_under or place.y > room.storey then
            continue
        end
        for number, corner in CORNERS do
            -- An inner corner has more of the room on both of its sides.
            local aside = place + vector.create(corner.x, 0, 0)
            local ahead = place + vector.create(0, 0, corner.z)
            local is_inner = table.find(room.floors, aside) ~= nil and table.find(room.floors, ahead) ~= nil
            if not kept[grid.get_index(place) * 4 + number] then
                fill_corner(furnishing, chance, style, place, corner, is_inner)
            end
        end
        for _, side in { "east", "south" } :: { Side } do
            local neighbor = grid.get_neighbor(place, side)
            local is_wide = #room.floors >= 3 and not room.stairs
            if style == "divided" and is_wide and table.find(room.floors, neighbor) and chance:choose_below(2) == 0 then
                add_divider(furnishing, place, side)
            end
        end
    end
end

-- Keeps the corners with a hole, above and below it. Returns one more corner of each
-- room, to put something in.
local function choose_corners(plan: Plan, chance: Chance): ({ [number]: boolean }, { vector })
    local kept: { [number]: boolean } = {}
    for _, hole in plan.holes do
        local number = table.find(CORNERS, hole.corner) or 1
        kept[grid.get_index(hole.place) * 4 + number] = true
        kept[grid.get_index(hole.place - vector.create(0, 1, 0)) * 4 + number] = true
    end
    local corners = {}
    for index, room in plan.rooms do
        for _ = 1, 40 do
            local place = room.floors[1 + chance:choose_below(#room.floors)]
            local number = 1 + chance:choose_below(#CORNERS)
            local corner = grid.get_index(place) * 4 + number
            local is_goal_door = index == plans.GOAL and place == plan.goal_door.place
            if not kept[corner] and not is_beside_ramp(room, place) and not is_goal_door then
                kept[corner] = true
                corners[index] = grid.get_middle(place) + CORNERS[number] * 5
                break
            end
        end
    end
    return kept, corners
end

function rooms.build(plan: Plan, chance: Chance): Built
    local kept, corners = choose_corners(plan, chance)
    local built: Built = { air = {}, parts = {}, corners = corners, heights = {} }
    for number, room in plan.rooms do
        local air = {}
        local furnishing: Furnishing = { ground = rooms.get_ground(room.rects), parts = built.parts }
        if number ~= plans.GOAL then
            fill_room(plan, chance, room, furnishing, kept)
        end
        local low = grid.get_middle(vector.create(0, room.storey, 0)).y
        local height = grid.STOREY_CELLS - FLOOR_THICKNESS
        if room.stairs then
            height += grid.STOREY_CELLS
            add_stairs(room, room.stairs, built.parts)
        else
            height -= chance:choose_below(3)
        end
        built.heights[number] = height
        add_boxes(air, furnishing.ground, low, low + height)
        add_windows(plan, chance, number, air)
        built.air[number] = air
    end
    for _, door in plan.doors do
        table.insert(built.air[plan.owners[grid.get_index(door.place)]], rooms.make_doorway(door))
    end
    for _, hole in plan.holes do
        local upper = plan.owners[grid.get_index(hole.place)]
        local lower = plan.owners[grid.get_index(hole.place - vector.create(0, 1, 0))]
        local top = grid.get_middle(hole.place).y
        local bottom = top - grid.STOREY_CELLS + built.heights[lower]
        add_boxes(built.air[upper], { get_corner(hole.place, hole.corner, 3, 7) }, bottom, top)
    end
    return built
end

return rooms
