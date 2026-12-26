-- The parts of a dungeon fit together, and each of its keys has a lock. A mistake may
-- be in only one dungeon of many.

local types = require("@check")

type Set = { kind: string, seeds: number, shape: vector? }

local SETS: { Set } = {
    { kind = "dungeon", seeds = 64 },
    { kind = "dungeon", seeds = 8, shape = vector.create(2, 5, 1) },
    { kind = "dungeon", seeds = 8, shape = vector.create(4, 16, 4) },
    { kind = "crypt", seeds = 24 },
    { kind = "chasm", seeds = 24 },
    { kind = "stacked", seeds = 1 },
}

-- An error in a script stops the game, so many are made.
local MADE = 500

local function has_overlap(a: types.Box, b: types.Box): boolean
    local low = vector.max(a.low, b.low)
    local high = vector.min(a.low + a.size, b.low + b.size)
    return low.x < high.x and low.y < high.y and low.z < high.z
end

local function has_overlaps(boxes: { types.Box }): boolean
    local sorted = table.clone(boxes)
    table.sort(sorted, function(a: types.Box, b: types.Box)
        return a.low.x < b.low.x
    end)
    for index, box in sorted do
        for other = index + 1, #sorted do
            if sorted[other].low.x >= box.low.x + box.size.x then
                break
            end
            if has_overlap(box, sorted[other]) then
                return true
            end
        end
    end
    return false
end

local function is_in_any(boxes: { types.Box }, place: vector): boolean
    for _, box in boxes do
        if vector.clamp(place, box.low, box.low + box.size) == place then
            return true
        end
    end
    return false
end

-- Each key place has a lock of its own, and says where the door of that is.
local function has_matching_locks(dungeon: types.Dungeon): boolean
    local doors: { [number]: vector } = {}
    local count = 0
    for _, object in dungeon.objects do
        for index = 0, (if object.kind == "lock" then object.values.lock_count or 0 else 0) - 1 do
            local lock = object.values.lock + index
            if doors[lock] then
                return false
            end
            doors[lock] = object.place
            count += 1
        end
    end
    for _, object in dungeon.objects do
        if object.kind == "key_place" then
            local lock = object.values.lock
            if doors[lock] ~= object.place + object.values.door_offset then
                return false
            end
            doors[lock] = nil
            count -= 1
        end
    end
    return count == 0
end

-- Keys, chests and spawners stand on a floor, not in the rock or over a pit.
local function has_objects_in_place(dungeon: types.Dungeon, air: { types.Box }): boolean
    for _, object in dungeon.objects do
        if object.kind == "key_place" or object.kind == "chest" or object.kind == "spawner" then
            local middle = object.place + (object.values.box or vector.zero) / 2
            -- A little to one side, as it may be on the line between two boxes.
            local above = vector.create(middle.x + 0.1, object.place.y + 0.3, middle.z + 0.1)
            local below = above - vector.create(0, 0.5, 0)
            if
                not is_in_any(air, above)
                or is_in_any(dungeon.pieces, above)
                or not is_in_any(dungeon.pieces, below)
            then
                return false
            end
        end
    end
    return true
end

-- The land has a hole only over the envelope.
local function is_inside(dungeon: types.Dungeon, air: { types.Box }): boolean
    for _, box in air do
        local high = box.low + box.size
        if vector.max(box.low, vector.zero) ~= box.low or vector.min(high, dungeon.size) ~= high then
            return false
        end
    end
    return true
end

-- A client makes the dungeon for itself, whatever it made before.
local function is_same(a: types.Dungeon, b: types.Dungeon): boolean
    for index, piece in a.pieces do
        local other = b.pieces[index]
        if not other or piece.low ~= other.low or piece.size ~= other.size then
            return false
        end
    end
    for index, object in a.objects do
        local other = b.objects[index]
        if not other or object.kind ~= other.kind or object.place ~= other.place then
            return false
        end
    end
    return #a.pieces == #b.pieces and #a.objects == #b.objects
end

local function check_parts(check: types.Check, dungeon: types.Dungeon, name: string)
    local air: { types.Box } = {}
    for _, space in dungeon.spaces do
        table.move(space, 1, #space, #air + 1, air)
    end
    check.expect(is_inside(dungeon, air), `{name} is all inside its envelope`)
    check.expect(not has_overlaps(air), `{name} has rooms that do not overlap`)
    check.expect(not has_overlaps(dungeon.pieces), `{name} has no two pieces in one place`)
    check.expect(has_matching_locks(dungeon), `{name} has a key for each lock, and a lock for each key`)
    check.expect(has_objects_in_place(dungeon, air), `{name} has its objects on floors`)
end

return function(check: types.Check)
    local firsts: { types.Dungeon } = {}
    for index, set in SETS do
        firsts[index] = check.make_dungeon(set.kind, 1, set.shape)
        for seed = 1, set.seeds do
            local name = `{set.kind}:{seed}` .. (if set.shape then ` of {set.shape}` else "")
            check_parts(check, check.make_dungeon(set.kind, seed, set.shape), name)
        end
    end
    for seed = 1000, 999 + MADE do
        check.make_dungeon("dungeon", seed)
    end
    for index, set in SETS do
        local again = check.make_dungeon(set.kind, 1, set.shape)
        check.expect(is_same(firsts[index], again), `{set.kind}:1 is the same when it is made again`)
    end
end
